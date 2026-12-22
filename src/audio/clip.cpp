// AudioClip: immutable stereo samples, the WAV and Ogg Vorbis loaders, and
// the live-clip budget (audio.hpp). Sample storage is the library's
// allocator's (detail::library_allocate), charged to the budget before it is
// taken; a failed load publishes nothing and gives its charge back. Vorbis is
// stx_vorbis's stb-compatible decoder (the only one; the stb option is gone).
#include "gui_forms/audio/audio.hpp"
#include "clip_access.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "../core/collections/array.hpp"
#include "../platform/library_files.hpp"
#include "../platform/stxlib_bridge.hpp"
#include "stx_vorbis/stb_compatible.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stxlib/audio.hpp>
#include <stxlib/buffer.hpp>
#include <stxlib/casts.hpp>
#include <stxlib/files.hpp>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms {
namespace {
constexpr std::uint64_t maximum_seconds = 600;
// The most frames any clip may hold: 600 seconds at the highest rate.
constexpr std::uint64_t maximum_any_frames = maximum_seconds * audio_maximum_rate;
constexpr std::uint64_t clip_budget = 512ULL * 1024 * 1024;
constexpr std::uint64_t file_limit = 256ULL * 1024 * 1024;
constexpr std::uint64_t ogg_file_limit = 64ULL * 1024 * 1024;
constexpr std::size_t vorbis_arena_bytes = 16 * 1024 * 1024;
// The decoder's open is serialized: stb's lineage initializes process-wide
// tables on open, and the stx decoder keeps that contract.
stxlib::Mutex& vorbis_open_mutex() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static detail::ProcessStatic<stxlib::Mutex> value{};
    return value.get();
}
std::atomic<std::uint64_t> clip_bytes{0};
#ifdef GUI_FORMS_AUDIO_TESTING
thread_local std::size_t test_arena_bytes = vorbis_arena_bytes;
thread_local CancellationFlag* test_flag_after_chunk = nullptr;
thread_local std::uint64_t test_clip_budget = clip_budget;
#endif

bool rate_supported(const std::uint32_t rate) noexcept {
    const bool supported = rate >= audio_minimum_rate && rate <= audio_maximum_rate;
    return supported;
}

bool charge_clip(const std::uint64_t bytes) noexcept {
    std::uint64_t budget = clip_budget;
#ifdef GUI_FORMS_AUDIO_TESTING
    budget = test_clip_budget;
#endif
    std::uint64_t current = clip_bytes.load();
    while (current <= budget && bytes <= budget - current) {
        const bool accepted = clip_bytes.compare_exchange_weak(current, current + bytes);
        if (accepted) {
            return true;
        }
    }
    return false;
}

void refund_clip(const std::uint64_t bytes) noexcept { static_cast<void>(clip_bytes.fetch_sub(bytes)); }

// One block of the library's allocator, released unless handed on.
class LibraryBlock final {
public:
    LibraryBlock() noexcept = default;
    LibraryBlock(const LibraryBlock&) = delete;
    LibraryBlock& operator=(const LibraryBlock&) = delete;
    LibraryBlock(LibraryBlock&&) = delete;
    LibraryBlock& operator=(LibraryBlock&&) = delete;
    ~LibraryBlock() { detail::library_release(block_); }
    // False when the allocator refuses.
    [[nodiscard]] bool allocate(const std::size_t bytes, const std::size_t alignment) noexcept {
        detail::library_release(block_);
        block_ = detail::library_allocate(bytes == 0 ? 1 : bytes, alignment);
        const bool allocated = block_ != nullptr;
        return allocated;
    }
    [[nodiscard]] void* get() const noexcept { return block_; }
    // Takes `other`'s block in place of this one's, which is released.
    void replace_with(LibraryBlock& other) noexcept {
        detail::library_release(block_);
        block_ = other.block_;
        other.block_ = nullptr;
    }
    [[nodiscard]] void* release() noexcept {
        void* const block = block_;
        block_ = nullptr;
        return block;
    }
private:
    void* block_{nullptr};
};

// A charge to the clip budget, refunded unless a clip takes it.
class ClipCharge final {
public:
    ClipCharge() noexcept = default;
    ClipCharge(const ClipCharge&) = delete;
    ClipCharge& operator=(const ClipCharge&) = delete;
    ClipCharge(ClipCharge&&) = delete;
    ClipCharge& operator=(ClipCharge&&) = delete;
    ~ClipCharge() { if (bytes_ != 0) { refund_clip(bytes_); } }
    [[nodiscard]] bool take(const std::uint64_t bytes) noexcept {
        if (!charge_clip(bytes)) { return false; }
        bytes_ = bytes;
        return true;
    }
    // Adds `bytes` to what this charge holds.
    [[nodiscard]] bool grow(const std::uint64_t bytes) noexcept {
        if (!charge_clip(bytes)) { return false; }
        bytes_ += bytes;
        return true;
    }
    [[nodiscard]] std::uint64_t release() noexcept {
        const std::uint64_t bytes = bytes_;
        bytes_ = 0;
        return bytes;
    }
private:
    std::uint64_t bytes_{0};
};

// Bytes of a file in memory. The readers below take the run that starts
// where they read, from subspan, so no position is computed by hand.
using Bytes = std::span<const unsigned char>;

std::uint32_t little32(const Bytes bytes) {
    const std::uint32_t value = static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
    return value;
}
std::uint16_t little16(const Bytes bytes) {
    const std::uint16_t value = static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[0]) | (static_cast<std::uint16_t>(bytes[1]) << 8));
    return value;
}
bool tag(const Bytes bytes, const char* text) {
    const bool matches = bytes[0] == text[0] && bytes[1] == text[1] && bytes[2] == text[2] && bytes[3] == text[3];
    return matches;
}
// `bytes` holds exactly output.size() samples (the caller read that many).
bool decode_pcm16(const Bytes bytes, std::span<float> output) {
    Bytes rest = bytes;
    for (float& target : output) {
        const std::uint16_t encoded = little16(rest);
        rest = rest.subspan(2);
        const std::int16_t sample = std::bit_cast<std::int16_t>(encoded);
        target = static_cast<float>(sample) / 32768.0f;
    }
    return true;
}
bool decode_float32(const Bytes bytes, std::span<float> output) {
    Bytes rest = bytes;
    for (float& target : output) {
        const std::uint32_t encoded = little32(rest);
        rest = rest.subspan(4);
        const float sample = std::bit_cast<float>(encoded);
        if (!std::isfinite(sample) || sample < -1 || sample > 1) { return false; }
        target = sample;
    }
    return true;
}
constexpr std::array<std::uint32_t, 256> make_ogg_crc_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        std::uint32_t value = static_cast<std::uint32_t>(i) << 24;
        for (std::uint32_t bit = 0; bit < 8; ++bit) {
            value = (value & 0x80000000U) != 0 ? (value << 1) ^ 0x04c11db7U : value << 1;
        }
        table[i] = value;
    }
    return table;
}
constexpr std::array<std::uint32_t, 256> ogg_crc_table = make_ogg_crc_table();
std::uint32_t ogg_crc(std::span<const unsigned char> page) {
    std::uint32_t crc = 0;
    // The checksum field is treated as four zero bytes by the Ogg checksum.
    for (std::size_t i = 0; i < page.size(); ++i) {
        const unsigned char value = i >= 22 && i < 26 ? 0 : page[i];
        crc = (crc << 8) ^ ogg_crc_table[(crc >> 24) ^ value];
    }
    return crc;
}

// Whether a load was asked to stop: never, without a flag.
bool cancelled(const CancellationFlag* const cancellation) noexcept {
    const bool requested = cancellation != nullptr && (*cancellation).requested();
    return requested;
}

struct OggExtent final {
    std::uint64_t frames{};
    AudioStatus status{AudioStatus::invalid_format};
};
// Validate complete framing before passing packets to the codec. Reject chained
// streams, missing end pages, damaged checksums and inconsistent continuation.
OggExtent inspect_ogg(std::span<const unsigned char> bytes, const CancellationFlag* const cancellation) {
    std::size_t offset = 0;
    std::uint32_t serial = 0;
    std::uint32_t sequence = 0;
    std::uint64_t previous_granule = 0;
    bool continued = false;
    while (offset < bytes.size()) {
        if (cancelled(cancellation)) { return {0, AudioStatus::cancelled}; }
        // The page from its first byte to the end of the file.
        const Bytes header = bytes.subspan(offset);
        if (header.size() < 27) { return {}; }
        const std::uint32_t flags = header[5];
        const std::size_t segments = header[26];
        if (!tag(header, "OggS") || header[4] != 0 || flags > 7 ||
            segments == 0 || header.size() < 27 + segments) { return {}; }
        if (offset == 0) {
            if (flags != 2) { return {}; }
            serial = little32(header.subspan(14));
        } else if ((flags & 2) != 0) { return {}; }
        if (little32(header.subspan(14)) != serial || little32(header.subspan(18)) != sequence ||
            ((flags & 1) != 0) != continued) { return {}; }
        ++sequence;
        const Bytes lacing = header.subspan(27, segments);
        std::size_t page_bytes = 27 + segments;
        for (const unsigned char lace : lacing) { page_bytes += lace; }
        if (page_bytes > header.size()) { return {}; }
        const Bytes page = header.first(page_bytes);
        const std::uint32_t checksum = ogg_crc(page);
        if (checksum != little32(header.subspan(22))) { return {}; }
        continued = lacing.back() == 255;
        const std::uint64_t granule = static_cast<std::uint64_t>(little32(header.subspan(6))) |
                                      (static_cast<std::uint64_t>(little32(header.subspan(10))) << 32);
        if (granule != std::numeric_limits<std::uint64_t>::max()) {
            if (granule < previous_granule || granule > maximum_any_frames) { return {}; }
            previous_granule = granule;
        }
        offset += page_bytes;
        if ((flags & 4) != 0) {
            if (offset != bytes.size() || continued || granule == 0 || granule > maximum_any_frames) { return {}; }
            return {granule, AudioStatus::ok};
        }
    }
    return {};
}

struct VorbisOwner final {
    // Member order keeps input and arena alive until the decoder has closed.
    LibraryBlock input{};
    LibraryBlock arena{};
    stb_vorbis* decoder{};
    VorbisOwner() = default;
    VorbisOwner(const VorbisOwner&) = delete;
    VorbisOwner& operator=(const VorbisOwner&) = delete;
    VorbisOwner(VorbisOwner&&) = delete;
    VorbisOwner& operator=(VorbisOwner&&) = delete;
    ~VorbisOwner() { if (decoder != nullptr) { stb_vorbis_close(decoder); } }
};

} // namespace

AudioClipResult AudioClipAccess::publish(float* const samples, const std::size_t sample_count,
                                         const std::uint32_t rate, const std::uint64_t charged) noexcept {
    try {
        // The clip from the library's allocator (LibraryAllocated), its
        // control block from LibraryAllocator. A refused control block
        // deletes the clip before it holds the samples or the charge.
        std::shared_ptr<AudioClip> clip(new AudioClip(), std::default_delete<AudioClip>(), LibraryAllocator<AudioClip>());
        AudioClip& owned = *clip;
        owned.samples_ = samples;
        owned.sample_count_ = sample_count;
        owned.rate_ = rate;
        owned.charged_bytes_ = charged;
        AudioClipResult result{std::move(clip), AudioStatus::ok};
        return result;
    } catch (const std::bad_alloc&) {
        return {{}, AudioStatus::allocation_failed};
    }
}

namespace {

// Hands a charged block to a new clip; both go back when it is refused.
AudioClipResult publish_clip(LibraryBlock& samples, const std::size_t sample_count, const std::uint32_t rate,
                             ClipCharge& charge) noexcept {
    const std::uint64_t bytes = static_cast<std::uint64_t>(sample_count) * sizeof(float);
    AudioClipResult result = AudioClipAccess::publish(static_cast<float*>(samples.get()), sample_count, rate, bytes);
    if (result.status == AudioStatus::ok) {
        static_cast<void>(samples.release());
        static_cast<void>(charge.release());
    }
    return result;
}

} // namespace

AudioClip::~AudioClip() {
    detail::library_release(samples_);
    if (charged_bytes_ != 0) { refund_clip(charged_bytes_); }
}
std::span<const float> AudioClip::samples() const noexcept {
    const std::span<const float> view(samples_, sample_count_);
    return view;
}
std::uint64_t AudioClip::frames() const noexcept {
    const std::uint64_t count = sample_count_ / 2;
    return count;
}
std::uint32_t AudioClip::rate() const noexcept { return rate_; }

std::uint64_t AudioClipAccess::maximum_frames(const std::uint32_t rate) noexcept {
    const std::uint64_t frames = maximum_seconds * rate;
    return frames;
}

AudioClipResult AudioClip::copy(std::span<const float> stereo, const std::uint32_t rate) {
    if (!rate_supported(rate)) { return {{}, AudioStatus::invalid_format}; }
    if (stereo.empty() || stereo.size() % 2 != 0 || stereo.size() / 2 > AudioClipAccess::maximum_frames(rate)) {
        return {{}, AudioStatus::invalid_format};
    }
    for (const float sample : stereo) {
        if (!std::isfinite(sample) || sample < -1 || sample > 1) {
            return {{}, AudioStatus::invalid_value};
        }
    }
    const std::uint64_t bytes = stereo.size_bytes();
    ClipCharge charge{};
    if (!charge.take(bytes)) { return {{}, AudioStatus::quota_exceeded}; }
    LibraryBlock samples{};
    if (!samples.allocate(static_cast<std::size_t>(bytes), alignof(float))) {
        return {{}, AudioStatus::allocation_failed};
    }
    std::copy(stereo.begin(), stereo.end(), static_cast<float*>(samples.get()));
    AudioClipResult result = publish_clip(samples, stereo.size(), rate, charge);
    return result;
}

AudioClipResult AudioClipAccess::at_rate(const std::shared_ptr<const AudioClip>& clip, const std::uint32_t rate) {
    if (!clip || !rate_supported(rate)) { return {{}, AudioStatus::invalid_value}; }
    const AudioClip& source = *clip;
    if (source.rate() == rate) {
        AudioClipResult same{clip, AudioStatus::ok};
        return same;
    }
    const std::uint64_t frames = stxlib::audio::converted_frames(source.frames(), source.rate(), rate);
    if (frames == 0 || frames > static_cast<std::uint64_t>(SIZE_MAX / (2 * sizeof(float)))) {
        return {{}, AudioStatus::invalid_value};
    }
    const std::size_t sample_count = static_cast<std::size_t>(frames * 2);
    const std::uint64_t bytes = static_cast<std::uint64_t>(sample_count) * sizeof(float);
    ClipCharge charge{};
    if (!charge.take(bytes)) { return {{}, AudioStatus::quota_exceeded}; }
    LibraryBlock samples{};
    if (!samples.allocate(static_cast<std::size_t>(bytes), alignof(float))) {
        return {{}, AudioStatus::allocation_failed};
    }
    float* const output = static_cast<float*>(samples.get());
    const std::span<const float> input = source.samples();
    const stxlib::OperationStatus converted = stxlib::audio::convert_rate(
        platform::stxlib_view(input), 2, source.rate(), rate, stxlib::MutableView<float>(output, sample_count));
    if (converted.failed()) {
        const AudioStatus status = (*converted.error()).kind() == stxlib::ErrorKind::out_of_memory ?
            AudioStatus::allocation_failed : AudioStatus::invalid_value;
        return {{}, status};
    }
    // Conversion rings past full scale near a full-scale edge; a clip holds
    // [-1,1] only.
    for (std::size_t index = 0; index < sample_count; ++index) {
        output[index] = std::clamp(output[index], -1.0f, 1.0f);
    }
    AudioClipResult result = publish_clip(samples, sample_count, rate, charge);
    return result;
}

AudioClipResult AudioClip::load_wav(const std::filesystem::path& path, std::uint64_t trim_frames) {
    try {
        const std::optional<std::uint64_t> regular_bytes = gui_forms::platform::regular_file_bytes(path);
        if (!regular_bytes.has_value()) { return {{}, AudioStatus::file_error}; }
        const std::uint64_t file_bytes = *regular_bytes;
        if (file_bytes < 44 || file_bytes > file_limit) { return {{}, AudioStatus::invalid_format}; }
        // A file that cannot be opened reads nothing, which the RIFF check
        // refuses as before.
        stxlib::OperationResult<stxlib::File> opened = gui_forms::platform::open_file(path, stxlib::FileMode::read);
        if (opened.failed()) { return {{}, AudioStatus::invalid_format}; }
        stxlib::File& file = *opened.value();
        stx::Array<unsigned char, 64> header_bytes{};
        unsigned char* const header_storage = header_bytes.data();
        // The header read last, from its first byte.
        const Bytes header(header_storage, header_bytes.size());
        const bool riff_read = gui_forms::platform::read_exactly_at(file, 0, header_storage, 12);
        if (!riff_read || !tag(header, "RIFF") || !tag(header.subspan(8), "WAVE") ||
            static_cast<std::uint64_t>(little32(header.subspan(4))) + 8 != file_bytes) {
            return {{}, AudioStatus::invalid_format};
        }
        std::uint64_t position = 12;
        std::uint64_t data_offset = 0;
        std::uint64_t data_bytes = 0;
        std::uint32_t sample_bytes = 0;
        std::uint32_t rate = 0;
        bool format_seen = false;
        while (position + 8 <= file_bytes) {
            const bool chunk_read = gui_forms::platform::read_exactly_at(file, position, header_storage, 8);
            std::uint64_t chunk_bytes = little32(header.subspan(4));
            if (!chunk_read || chunk_bytes > file_bytes - position - 8) {
                return {{}, AudioStatus::invalid_format};
            }
            if (tag(header, "fmt ")) {
                if (format_seen || chunk_bytes < 16 || chunk_bytes > header.size()) {
                    return {{}, AudioStatus::invalid_format};
                }
                const bool format_read = gui_forms::platform::read_exactly_at(
                    file, position + 8, header_storage, static_cast<std::size_t>(chunk_bytes));
                std::uint32_t encoding = little16(header);
                std::uint32_t bits = little16(header.subspan(14));
                sample_bytes = bits / 8;
                rate = little32(header.subspan(4));
                if (!format_read || little16(header.subspan(2)) != 2 || !rate_supported(rate) ||
                    !((encoding == 1 && bits == 16) || (encoding == 3 && bits == 32)) ||
                    little16(header.subspan(12)) != sample_bytes * 2 ||
                    static_cast<std::uint64_t>(little32(header.subspan(8))) !=
                        static_cast<std::uint64_t>(sample_bytes) * 2 * rate) {
                    return {{}, AudioStatus::invalid_format};
                }
                format_seen = true;
            } else if (tag(header, "data")) {
                if (data_offset != 0) { return {{}, AudioStatus::invalid_format}; }
                data_offset = position + 8;
                data_bytes = chunk_bytes;
            }
            position += 8 + chunk_bytes + (chunk_bytes & 1);
        }
        if (!format_seen || data_offset == 0 || data_bytes == 0 || position != file_bytes ||
            data_bytes % (sample_bytes * 2) != 0) { return {{}, AudioStatus::invalid_format}; }
        std::uint64_t frames = data_bytes / (sample_bytes * 2);
        if (frames > AudioClipAccess::maximum_frames(rate) || trim_frames > frames) {
            return {{}, AudioStatus::invalid_format};
        }
        // One bounded conversion workspace (the file is at most 256 MiB, so
        // at most twice that), independent of the live-clip budget. Hold its
        // STXlib owner across the walk and the final copy into the clip.
        const std::size_t samples = static_cast<std::size_t>(frames * 2U);
        stxlib::OperationResult<stxlib::Buffer<float>> allocation = stxlib::Buffer<float>::allocate_zeroed(samples);
        if (allocation.failed()) {
            return {{}, AudioStatus::allocation_failed};
        }
        stxlib::Buffer<float> decoded = std::move(allocation).take_value();
        std::uint64_t read_offset = data_offset;
        stx::Array<unsigned char, 8192> block{};
        using DecodeKernel = bool (*)(Bytes, std::span<float>);
        const DecodeKernel decode = sample_bytes == 2 ? &decode_pcm16 : &decode_float32;
        stx::View<float> remaining{std::span<float>(decoded.mutable_view().data(), samples)};
        while (!remaining.empty()) {
            const std::size_t count = std::min(remaining.size(), block.size() / sample_bytes);
            const std::size_t block_bytes = count * sample_bytes;
            if (!gui_forms::platform::read_exactly_at(file, read_offset, block.data(), block_bytes)) {
                return {{}, AudioStatus::file_error};
            }
            read_offset += block_bytes;
            // count is bounded by both the source block and the remaining loan.
            const std::optional<stx::View<float>> destination = remaining.take(count);
            const bool valid = decode(Bytes(block.data(), block_bytes), (*destination).unchecked_span());
            if (!valid) { return {{}, AudioStatus::invalid_value}; }
        }
        std::size_t count = static_cast<std::size_t>((trim_frames == 0 ? frames : trim_frames) * 2);
        const std::span<const float> trimmed(decoded.view().data(), count);
        AudioClipResult result = copy(trimmed, rate);
        return result;
    } catch (const std::bad_alloc&) {
        return {{}, AudioStatus::allocation_failed};
    }
}

namespace {

// The decode of one Ogg Vorbis file into a published clip.
AudioClipResult decode_ogg(const std::filesystem::path& path, const CancellationFlag* const cancellation) {
    if (cancelled(cancellation)) { return {{}, AudioStatus::cancelled}; }
    const std::optional<std::uint64_t> regular_bytes = gui_forms::platform::regular_file_bytes(path);
    if (!regular_bytes.has_value()) { return {{}, AudioStatus::file_error}; }
    const std::uint64_t file_bytes = *regular_bytes;
    if (file_bytes < 58 || file_bytes > ogg_file_limit) { return {{}, AudioStatus::invalid_format}; }
    VorbisOwner owner{};
    if (!owner.input.allocate(static_cast<std::size_t>(file_bytes), alignof(std::max_align_t))) {
        return {{}, AudioStatus::allocation_failed};
    }
    unsigned char* const input = static_cast<unsigned char*>(owner.input.get());
    stxlib::OperationResult<stxlib::File> opened = gui_forms::platform::open_file(path, stxlib::FileMode::read);
    if (opened.failed()) { return {{}, AudioStatus::file_error}; }
    stxlib::File& file = *opened.value();
    std::size_t offset = 0;
    while (offset < file_bytes) {
        if (cancelled(cancellation)) { return {{}, AudioStatus::cancelled}; }
        const std::size_t count = std::min<std::size_t>(65536, static_cast<std::size_t>(file_bytes) - offset);
        if (!gui_forms::platform::read_exactly_at(file, offset, input + offset, count)) {
            return {{}, AudioStatus::file_error};
        }
        offset += count;
    }
    // A file that grew while it was read is refused, as a byte past the
    // size taken first was.
    if (!gui_forms::platform::ends_at(file, offset)) { return {{}, AudioStatus::invalid_format}; }
    const std::span<const unsigned char> bytes(input, static_cast<std::size_t>(file_bytes));
    const OggExtent extent = inspect_ogg(bytes, cancellation);
    if (extent.status != AudioStatus::ok) { return {{}, extent.status}; }
    std::size_t arena_bytes = vorbis_arena_bytes;
#ifdef GUI_FORMS_AUDIO_TESTING
    arena_bytes = test_arena_bytes;
#endif
    if (!owner.arena.allocate(arena_bytes, alignof(std::max_align_t))) {
        return {{}, AudioStatus::allocation_failed};
    }
    const stb_vorbis_alloc allocation{static_cast<char*>(owner.arena.get()), static_cast<std::int32_t>(arena_bytes)};
    std::int32_t decoder_error = 0;
    {
        const stxlib::ScopedLock lock(vorbis_open_mutex());
        if (cancelled(cancellation)) { return {{}, AudioStatus::cancelled}; }
        owner.decoder = stb_vorbis_open_memory(input, static_cast<std::int32_t>(file_bytes), &decoder_error, &allocation);
    }
    if (owner.decoder == nullptr) {
        const AudioStatus status = decoder_error == VORBIS_outofmem ? AudioStatus::allocation_failed : AudioStatus::invalid_format;
        return {{}, status};
    }
    const stb_vorbis_info info = stb_vorbis_get_info(owner.decoder);
    if (info.channels != 2 || !rate_supported(info.sample_rate)) { return {{}, AudioStatus::invalid_format}; }
    const std::uint32_t rate = info.sample_rate;
    if (extent.frames > AudioClipAccess::maximum_frames(rate)) { return {{}, AudioStatus::invalid_format}; }
    if (cancelled(cancellation)) { return {{}, AudioStatus::cancelled}; }
    // The last page's granule is a claim, not a size (security audit
    // 2026-12-20, R-305): a few KB of valid pages can claim the whole clip
    // budget. So the sample block and its charge follow what the decoder
    // has produced: one second (or the claim) first, then doubling, never
    // past the claim; a claim the decode does not reach is refused below.
    const std::size_t sample_count = static_cast<std::size_t>(extent.frames * 2);
    const std::uint64_t first_frames = std::min<std::uint64_t>(extent.frames, rate);
    ClipCharge charge{};
    if (!charge.take(first_frames * 2 * sizeof(float))) { return {{}, AudioStatus::quota_exceeded}; }
    LibraryBlock samples{};
    if (!samples.allocate(static_cast<std::size_t>(first_frames * 2 * sizeof(float)), alignof(float))) {
        return {{}, AudioStatus::allocation_failed};
    }
    std::uint64_t capacity_frames = first_frames;
    // The clip's samples not yet decoded in the current block; each chunk
    // takes its run from the front.
    stx::View<float> unwritten{std::span<float>(static_cast<float*>(samples.get()), static_cast<std::size_t>(first_frames * 2))};
    std::array<float, 8192> block{};
    std::uint64_t decoded_frames = 0;
    for (;;) {
        if (cancelled(cancellation)) { return {{}, AudioStatus::cancelled}; }
        const std::int32_t frames = stb_vorbis_get_samples_float_interleaved(owner.decoder, 2, block.data(), static_cast<std::int32_t>(block.size()));
        decoder_error = stb_vorbis_get_error(owner.decoder);
        if (decoder_error != VORBIS__no_error || frames < 0 || frames > 4096) { return {{}, AudioStatus::invalid_format}; }
        if (frames == 0) { break; }
        const std::uint64_t count = static_cast<std::uint64_t>(frames);
        if (count > extent.frames - decoded_frames) {
            return {{}, AudioStatus::invalid_format};
        }
        if (count > capacity_frames - decoded_frames) {
            // Double, at least to this chunk, at most to the claim; charge
            // the difference before the block grows.
            std::uint64_t grown = std::max(capacity_frames * 2, decoded_frames + count);
            grown = std::min(grown, extent.frames);
            if (!charge.grow((grown - capacity_frames) * 2 * sizeof(float))) {
                return {{}, AudioStatus::quota_exceeded};
            }
            LibraryBlock larger{};
            if (!larger.allocate(static_cast<std::size_t>(grown * 2 * sizeof(float)), alignof(float))) {
                return {{}, AudioStatus::allocation_failed};
            }
            const std::span<const float> kept(static_cast<const float*>(samples.get()),
                                              static_cast<std::size_t>(decoded_frames * 2));
            const std::span<float> fresh(static_cast<float*>(larger.get()), static_cast<std::size_t>(grown * 2));
            std::copy(kept.begin(), kept.end(), fresh.begin());
            samples.replace_with(larger);
            unwritten = stx::View<float>{fresh.subspan(kept.size())};
            capacity_frames = grown;
        }
        const std::size_t chunk_samples = static_cast<std::size_t>(frames) * 2;
        // count fits what is left of the clip (checked above), so the take succeeds.
        const std::optional<stx::View<float>> destination = unwritten.take(chunk_samples);
        const std::span<float> target = (*destination).unchecked_span();
        const std::span<const float> decoded(block.data(), chunk_samples);
        for (std::size_t i = 0; i < chunk_samples; ++i) {
            if (!std::isfinite(decoded[i])) { return {{}, AudioStatus::invalid_value}; }
            target[i] = std::clamp(decoded[i], -1.0f, 1.0f);
        }
        decoded_frames += count;
#ifdef GUI_FORMS_AUDIO_TESTING
        if (test_flag_after_chunk != nullptr) { (*test_flag_after_chunk).request(); }
#endif
    }
    if (decoded_frames != extent.frames) { return {{}, AudioStatus::invalid_format}; }
    if (cancelled(cancellation)) { return {{}, AudioStatus::cancelled}; }
    AudioClipResult result = publish_clip(samples, sample_count, rate, charge);
    return result;
}

} // namespace

AudioClipResult AudioClip::load_ogg(const std::filesystem::path& path) {
    try {
        AudioClipResult result = decode_ogg(path, nullptr);
        return result;
    } catch (const std::bad_alloc&) {
        return {{}, AudioStatus::allocation_failed};
    }
}

AudioClipResult AudioClip::load_ogg(const std::filesystem::path& path, const CancellationFlag& cancellation) {
    try {
        AudioClipResult result = decode_ogg(path, &cancellation);
        return result;
    } catch (const std::bad_alloc&) {
        return {{}, AudioStatus::allocation_failed};
    }
}

#ifdef GUI_FORMS_AUDIO_TESTING
// Private test seams, declared by the tests that use them.
void audio_test_decode_limits(std::size_t arena_bytes, std::uint64_t budget) {
    test_arena_bytes = std::min(arena_bytes, vorbis_arena_bytes);
    test_clip_budget = std::min(budget, clip_budget);
}
void audio_test_cancel_flag_after_chunk(CancellationFlag* const flag) noexcept {
    test_flag_after_chunk = flag;
}
std::uint64_t audio_test_clip_bytes() {
    const std::uint64_t result = clip_bytes.load();
    return result;
}
#endif

}

#include "bundled_font_set.hpp"
#include "program_typefaces.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "../../failure/fail_fast.hpp"

#include "gui_forms/threading.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "stx_fontpack/loader.hpp"
#include "../../../platform/library_files.hpp"
#include "gui_forms/platform/page_files.hpp"

#if defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../../failure/fail_fast.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <stxlib/atomic_word.hpp>
#include <stxlib/casts.hpp>
#include <stxlib/files.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/result.hpp>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

namespace gui_forms::detail {
namespace {

// {file name, size in bytes, SHA-256}, generated at configure time.
constexpr BundledFaceRecord compiled_manifest[] = {
#include "bundled_font_manifest.inc"
};

constexpr BundledFaceUse face_uses[] = {
    // The roles' faces, generated at configure time (cmake/FontPack.cmake) from
    // assets/fonts/font-roles.manifest and the role lines of a program's own font-pack
    // manifest (GUI_FORMS_FONT_PACK_MANIFEST_FILE); every face named there is packed.
#include "bundled_face_roles.inc"
    // The fallback faces, in the order fallback selection tries them (tools/fallback_font_subsets.py,
    // FALLBACK_ORDER): the Japanese and Korean faces, then the minimal Chinese face (only the
    // GB 2312 level 1 hanzi those two lack), Arabic, Hebrew and the minimal Indic faces, then
    // emoji. A character both CJK faces hold draws from the Japanese face, unless the text's
    // language (FontSpec::language) is one a face is drawn for first: Korean text takes Han
    // characters from the Korean face, in its Korean forms.
    {"NotoSansCJKjp-Subset.otf", std::nullopt, 400, false, false, text_language('J', 'A', 'N', ' ')},
    {"NotoSansCJKkr-Subset.otf", std::nullopt, 400, false, false, text_language('K', 'O', 'R', ' ')},
    {"NotoSansCJKsc-Minimal.otf", std::nullopt, 400, false, false, text_language('Z', 'H', 'S', ' ')},
    {"NotoSansArabic-Minimal.ttf", std::nullopt, 400, false, false},
    {"NotoSansHebrew-Regular.ttf", std::nullopt, 400, false, false},
    {"NotoSansDevanagari-Minimal.ttf", std::nullopt, 400, false, false},
    {"NotoSansBengali-Minimal.ttf", std::nullopt, 400, false, false},
    {"NotoSansGurmukhi-Minimal.ttf", std::nullopt, 400, false, false},
    {"NotoEmoji-Regular.ttf", std::nullopt, 400, false, false},
};

#include "bundled_font_coverage.inc"

// The shared set and the source it reads: the embedded pack, or a directory; see
// shared_bundled_font_set.
struct SharedFontSet final {
    bool embedded_pack{};
    std::filesystem::path directory{};
    std::weak_ptr<BundledFontSet> set{};
};
SharedFontSet& shared_font_set() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<SharedFontSet> value{};
    return value.get();
}
// Guards shared_font_set: the hosts ask on the UI thread, GUI.Drawing's executors on theirs.
stxlib::Mutex& shared_font_set_mutex() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<stxlib::Mutex> value{};
    return value.get();
}

// The process's font lookups (bundled_font_diagnostics). The refusal and notice texts are
// guarded by font_refusal_mutex, as a host may read them from another thread.
std::atomic<std::uint64_t> font_lookups{0U};
std::atomic<std::uint64_t> font_lookups_without_source{0U};
std::atomic<std::uint8_t> last_font_source{static_cast<std::uint8_t>(BundledFontSource::none)};
std::atomic<std::uint32_t> fallback_faces_found{0U};
std::atomic<std::uint32_t> fallback_faces_expected{0U};
std::atomic<std::uint64_t> font_pack_refusals{0U};
stxlib::Mutex& font_refusal_mutex() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<stxlib::Mutex> value{};
    return value.get();
}
std::string& font_refusal() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<std::string> value{};
    return value.get();
}
std::string& font_notice() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<std::string> value{};
    return value.get();
}
std::string& font_pack_refusal() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<std::string> value{};
    return value.get();
}

// Records a pack refusal (bundled_font_pack_refusal); the process's first is also written to
// stderr. In a high-integrity build (cmake/HighIntegrity.cmake) a refused pack ends the process
// instead: a pack that does not open, or a group whose bytes fail their CRC-32C or do not decode,
// means the program's own bytes are not the ones it was built with, and it must not draw with
// missing faces. The set decodes every group when it is made there, so this happens at start.
void record_pack_refusal(const std::string& text) {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    detail::fail_fast("fonts.bundled_pack", text);
#else
    const std::uint64_t before = font_pack_refusals.fetch_add(1U, std::memory_order_relaxed);
    // Nowhere to report a failed write to standard error.
    if (before == 0U) {
        static_cast<void>(std::fprintf(stderr, "%s\n", text.c_str()));
    }
    const ProcessLock lock(font_refusal_mutex());
    font_pack_refusal() = text;
#endif
}

// Appends `directory` to `text` as UTF-8.
void append_directory(std::string& text, const std::filesystem::path& directory) {
    const std::u8string spelled = directory.u8string();
    text.append(stxlib::byte_view<const char>(spelled.data()), spelled.size());
}

// Appends the directories of `candidates` the lookup tried, each with its source, to `text`.
void append_tried_directories(std::string& text, std::span<const BundledFontCandidate> candidates) {
    std::size_t tried{};
    for (const BundledFontCandidate& candidate : candidates) {
        if (candidate.directory.empty()) {
            continue;
        }
        text.append(tried == 0U ? " " : ", ");
        text.append(bundled_font_source_name(candidate.source));
        text.append(" (");
        append_directory(text, candidate.directory);
        text.append(")");
        ++tried;
    }
    if (tried == 0U) {
        text.append(" no directory (the host could not find its own location)");
    }
}

// The refusal for a lookup that found nothing: the pack did not open, and when directories
// were honoured, none of `candidates` held the faces either.
std::string refusal_text(const BundledFontLookup& lookup) {
    std::string text =
        "GUI.Forms: the embedded font pack does not open (it is damaged or truncated), so windows draw no text";
    if (lookup.directories_honoured) {
        text.append("; no development font directory holds the required faces either, tried");
        append_tried_directories(text, lookup.candidates);
        text.append(". Set GUI_FORMS_FONT_DIR to assets/fonts");
    }
    text.append(".");
    return text;
}

// The notice for a development lookup whose directories held no faces, so the pack serves.
std::string development_notice_text(std::span<const BundledFontCandidate> candidates) {
    std::string text = "GUI.Forms: no development font directory holds the required faces, tried";
    append_tried_directories(text, candidates);
    text.append("; the embedded font pack is used.");
    return text;
}

// Whether `use` is a bundled fallback face: optional, and serving any role.
[[nodiscard]] bool is_fallback_face(const BundledFaceUse& use) noexcept {
    const bool fallback = !use.role && !use.required;
    return fallback;
}

// The fallback faces of face_uses.
[[nodiscard]] std::uint32_t fallback_face_total() noexcept {
    std::uint32_t total{};
    for (const BundledFaceUse& use : face_uses) {
        if (is_fallback_face(use)) {
            ++total;
        }
    }
    return total;
}

// Counts the fallback faces `directory` holds as regular files, and appends each absent one's
// name to `absent`, comma-separated.
[[nodiscard]] std::uint32_t count_fallback_faces(const std::filesystem::path& directory, std::string& absent) {
    std::uint32_t found{};
    for (const BundledFaceUse& use : face_uses) {
        if (!is_fallback_face(use)) {
            continue;
        }
        const bool present = platform::names_regular_file(directory / use.file_name);
        if (present) {
            ++found;
            continue;
        }
        if (!absent.empty()) {
            absent.append(", ");
        }
        absent.append(use.file_name);
    }
    return found;
}

// Counts the fallback faces the opened pack `index` holds, and appends each absent one's name
// to `absent`, comma-separated.
[[nodiscard]] std::uint32_t count_packed_fallback_faces(const stx_fontpack::PackIndex& index, std::string& absent) {
    std::uint32_t found{};
    for (const BundledFaceUse& use : face_uses) {
        if (!is_fallback_face(use)) {
            continue;
        }
        bool present = false;
        for (std::uint32_t font = 0U; font < index.font_count; ++font) {
            const stx_fontpack::PackFont& packed = index.fonts[font];
            const std::string_view name(packed.name, packed.name_length);
            if (name == use.file_name) {
                present = true;
                break;
            }
        }
        if (present) {
            ++found;
            continue;
        }
        if (!absent.empty()) {
            absent.append(", ");
        }
        absent.append(use.file_name);
    }
    return found;
}

// The notice for a pack built without the fallback faces named in `absent`.
std::string packed_fallback_notice_text(std::uint32_t found, std::uint32_t expected, const std::string& absent) {
    std::string text = "GUI.Forms: the embedded font pack leaves out bundled fallback faces (";
    text.append(std::to_string(found));
    text.append(" of ");
    text.append(std::to_string(expected));
    text.append("; absent: ");
    text.append(absent);
    text.append("), so text only they cover draws as missing glyphs. Configure with "
                "GUI_FORMS_INSTALL_FALLBACK_FONTS=ON to embed them.");
    return text;
}

// Joins two notices with a space; either may be empty.
std::string joined_notice(std::string first, const std::string& second) {
    if (first.empty()) {
        return second;
    }
    if (!second.empty()) {
        first.append(" ");
        first.append(second);
    }
    return first;
}

// The notice for a directory lacking the fallback faces named in `absent`.
std::string fallback_notice_text(const std::filesystem::path& directory, std::uint32_t found,
                                 std::uint32_t expected, const std::string& absent) {
    std::string text = "GUI.Forms: the bundled fallback faces are not all installed (";
    text.append(std::to_string(found));
    text.append(" of ");
    text.append(std::to_string(expected));
    text.append(" in ");
    append_directory(text, directory);
    text.append("; absent: ");
    text.append(absent);
    text.append("), so text only they cover draws as missing glyphs. Install the fallback_fonts component "
                "(GUI_FORMS_INSTALL_FALLBACK_FONTS) or package the program with fallback_fonts.");
    return text;
}

// Pages from `reserve` that have not been handed to a SealedFontFace yet; released on every
// exit that does not hand them over.
class PageReservation final {
public:
    PageReservation(const SealedPageFunctions& pages, std::size_t bytes) noexcept
        : release_(pages.release), storage_((*pages.reserve)(bytes)), size_bytes_(bytes) {}
    ~PageReservation() {
        if (storage_ != nullptr) {
            (*release_)(storage_, size_bytes_);
        }
    }
    PageReservation(const PageReservation&) = delete;
    PageReservation& operator=(const PageReservation&) = delete;

    [[nodiscard]] std::byte* storage() const noexcept { return storage_; }
    // Called once a SealedFontFace owns the pages.
    void disown() noexcept { storage_ = nullptr; }

private:
    void (*release_)(std::byte* pages, std::size_t bytes) noexcept;
    std::byte* storage_;
    std::size_t size_bytes_;
};

// A decoded pack group, given back to its allocator on every exit (group_release leaves a
// refused, storage-less group as it is).
struct DecodedGroup final {
    stx_fontpack::LoadedGroup group{};
    DecodedGroup() = default;
    ~DecodedGroup() { stx_fontpack::group_release(group); }
    DecodedGroup(const DecodedGroup&) = delete;
    DecodedGroup& operator=(const DecodedGroup&) = delete;
};

// One worker call of a pack decode step on the pool: the step, the worker's index, and
// whether the pool started it (written by the call, read after the pool returns or refuses).
struct PoolWorkerCall final {
    const stx_fontpack::WorkerTask* task{};
    std::uint32_t worker{};
    std::atomic<bool> started{};
};

void run_pool_worker_call(void* context) noexcept {
    PoolWorkerCall& call = *static_cast<PoolWorkerCall*>(context);
    call.started.store(true, std::memory_order_release);
    const stx_fontpack::WorkerTask& task = *call.task;
    (*task.run)(task.context, call.worker);
}

// stx_fontpack's Executor::run_workers over the process's shared pool
// (gui_forms::AtomicThreadPool::run_shared): the step's calls go to it as one batch, which
// returns once every call has (its join), run on the pool or, when another caller holds it,
// in turn here. Either is correct for any step, whose calls may run in any order and never
// wait for one another (stx_fontpack/runtime.hpp). Nothing escapes: run_shared is noexcept.
void run_pool_workers(void* context, const stx_fontpack::WorkerTask& task) {
    static_cast<void>(context);
    const std::uint32_t count = std::min<std::uint32_t>(task.worker_count, stx_fontpack::kMaxWorkers);
    std::array<PoolWorkerCall, stx_fontpack::kMaxWorkers> calls{};
    std::array<gui_forms::AtomicTask, stx_fontpack::kMaxWorkers> entries{};
    for (std::uint32_t worker = 0U; worker < count; ++worker) {
        calls[worker].task = &task;
        calls[worker].worker = worker;
        entries[worker].entry = &run_pool_worker_call;
        entries[worker].context = &calls[worker];
    }
    static_cast<void>(gui_forms::AtomicThreadPool::run_shared(
        std::span<const gui_forms::AtomicTask>(entries.data(), count)));
}

// How many workers a pack decode splits a step into: one per processor, at most the
// loader's limit; 1 (serial) where no pool can run.
std::uint32_t decode_workers() noexcept {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return 1U;
#else
    const std::uint32_t hardware = stxlib::processor_count();
    const std::uint32_t workers = std::min<std::uint32_t>(hardware, stx_fontpack::kMaxWorkers);
    return workers < 2U ? 1U : workers;
#endif
}

// A once gate's states (BundledFontSet::OnceGate).
constexpr std::uint32_t gate_open = 0U;
constexpr std::uint32_t gate_running = 1U;
constexpr std::uint32_t gate_done = 2U;

} // namespace

std::span<const BundledFaceRecord> bundled_face_manifest() noexcept {
    const std::span<const BundledFaceRecord> manifest(compiled_manifest);
    return manifest;
}

std::span<const BundledFaceUse> bundled_face_uses() noexcept {
    const std::span<const BundledFaceUse> uses(face_uses);
    return uses;
}

std::span<const BundledFaceCoverage> bundled_face_coverages() noexcept {
    const std::span<const BundledFaceCoverage> coverages(generated_coverages);
    return coverages;
}

// lifetimebound: none, the coverage is generated static data
std::optional<std::span<const CodepointRange>> bundled_face_coverage(
    std::string_view file_name) noexcept {
    for (const BundledFaceCoverage& coverage : generated_coverages) {
        if (coverage.file_name != file_name) {
            continue;
        }
        for (const BundledFaceRecord& record : compiled_manifest) {
            if (record.file_name == file_name && record.sha256_hex == coverage.sha256_hex) {
                return coverage.ranges;
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

bool development_font_directories() noexcept {
    // A guest reads the embedded pack only (cmake/Guest.cmake): no
    // directory, from the environment or the checkout.
#if defined(GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY) && !defined(GUI_FORMS_GUEST_BUILD)
    return true;
#else
    return false;
#endif
}

std::filesystem::path development_source_font_directory() {
#if defined(GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY)
    const std::filesystem::path directory(GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY);
#else
    const std::filesystem::path directory{};
#endif
    return directory;
}

std::shared_ptr<BundledFontSet> active_svg_fonts() {
    const stxlib::ScopedLock lock(shared_font_set_mutex());
    return shared_font_set().set.lock();
}

std::shared_ptr<BundledFontSet> shared_bundled_font_set(const std::filesystem::path& directory,
                                                        const SealedPageFunctions& pages) {
    const ProcessLock lock(shared_font_set_mutex());
    std::shared_ptr<BundledFontSet> set = shared_font_set().set.lock();
    if (set && !shared_font_set().embedded_pack && shared_font_set().directory == directory) {
        return set;
    }
    set = gui_forms::detail::make_library_shared<BundledFontSet>(directory, pages);
    shared_font_set().embedded_pack = false;
    shared_font_set().directory = directory;
    shared_font_set().set = set;
    return set;
}

std::shared_ptr<BundledFontSet> shared_bundled_font_set(const BundledFontLocation& location,
                                                        const SealedPageFunctions& pages) {
    std::shared_ptr<BundledFontSet> set{};
    if (location.source == BundledFontSource::none) {
        return set;
    }
    if (location.source != BundledFontSource::embedded_pack) {
        set = shared_bundled_font_set(location.directory, pages);
        return set;
    }
    const ProcessLock lock(shared_font_set_mutex());
    set = shared_font_set().set.lock();
    if (set && shared_font_set().embedded_pack) {
        return set;
    }
    set = gui_forms::detail::make_library_shared<BundledFontSet>(bundled_font_pack(), pages);
    shared_font_set().embedded_pack = true;
    shared_font_set().directory.clear();
    shared_font_set().set = set;
    return set;
}

bool directory_holds_required_faces(const std::filesystem::path& directory) {
    if (directory.empty()) {
        return false;
    }
    for (const BundledFaceUse& use : face_uses) {
        if (!use.required) {
            continue;
        }
        const bool present = platform::names_regular_file(directory / use.file_name);
        if (!present) {
            return false;
        }
    }
    return true;
}

BundledFontLocation locate_bundled_fonts(const BundledFontLookup& lookup) {
    BundledFontLocation location{};
    if (lookup.directories_honoured) {
        for (const BundledFontCandidate& candidate : lookup.candidates) {
            if (!directory_holds_required_faces(candidate.directory)) {
                continue;
            }
            location.source = candidate.source;
            location.directory = candidate.directory;
            break;
        }
    }
    // The pack's index is a few kilobytes of fixed arrays: on the heap, not the stack. It is
    // read only to see that the pack opens and which fallback faces it holds.
    const std::unique_ptr<stx_fontpack::PackIndex> index = std::make_unique<stx_fontpack::PackIndex>();
    if (location.source == BundledFontSource::none && stx_fontpack::pack_open(lookup.pack, *index)) {
        location.source = BundledFontSource::embedded_pack;
    }
    font_lookups.fetch_add(1U, std::memory_order_relaxed);
    last_font_source.store(static_cast<std::uint8_t>(location.source), std::memory_order_relaxed);
    const std::uint32_t expected = fallback_face_total();
    fallback_faces_expected.store(expected, std::memory_order_relaxed);
    if (location.source == BundledFontSource::embedded_pack) {
        std::string absent{};
        const std::uint32_t found = count_packed_fallback_faces(*index, absent);
        fallback_faces_found.store(found, std::memory_order_relaxed);
        std::string notice{};
        if (lookup.directories_honoured) {
            notice = development_notice_text(lookup.candidates);
        }
        if (found != expected) {
            notice = joined_notice(std::move(notice), packed_fallback_notice_text(found, expected, absent));
        }
        const ProcessLock lock(font_refusal_mutex());
        font_refusal().clear();
        // Copied, not moved: the notice's own storage is this thread's.
        font_notice() = notice;
        return location;
    }
    if (location.source != BundledFontSource::none) {
        // A development directory: the fallback faces are optional there too, so count them
        // and keep a notice, but accept the directory either way.
        std::string absent{};
        const std::uint32_t found = count_fallback_faces(location.directory, absent);
        fallback_faces_found.store(found, std::memory_order_relaxed);
        std::string notice{};
        if (found != expected) {
            notice = fallback_notice_text(location.directory, found, expected, absent);
        }
        const ProcessLock lock(font_refusal_mutex());
        font_refusal().clear();
        // Copied, not moved: the notice's own storage is this thread's.
        font_notice() = notice;
        return location;
    }
    fallback_faces_found.store(0U, std::memory_order_relaxed);
    const std::string refusal = refusal_text(lookup);
    const std::uint64_t before = font_lookups_without_source.fetch_add(1U, std::memory_order_relaxed);
    // Nowhere to report a failed write to standard error.
    if (before == 0U) {
        static_cast<void>(std::fprintf(stderr, "%s\n", refusal.c_str()));
    }
    const ProcessLock lock(font_refusal_mutex());
    font_refusal() = refusal;
    font_notice().clear();
    return location;
}

BundledFontLocation locate_bundled_fonts(std::span<const BundledFontCandidate> candidates) {
    BundledFontLookup lookup{};
    lookup.candidates = candidates;
    lookup.directories_honoured = development_font_directories();
    lookup.pack = bundled_font_pack();
    const BundledFontLocation location = locate_bundled_fonts(lookup);
    return location;
}

namespace {

// SealedFontFace::held_bytes: counted as faces are made and destroyed.
std::atomic<std::size_t> sealed_face_bytes{0U};

} // namespace

SealedFontFace::SealedFontFace(const SealedPageFunctions& pages, std::byte* storage,
                               std::size_t size_bytes) noexcept
    : release_(pages.release), storage_(storage), size_bytes_(size_bytes) {
    sealed_face_bytes.fetch_add(size_bytes_, std::memory_order_relaxed);
}

SealedFontFace::~SealedFontFace() {
    // The typeface reads the pages: it goes first.
    typeface_.reset();
    (*release_)(storage_, size_bytes_);
    sealed_face_bytes.fetch_sub(size_bytes_, std::memory_order_relaxed);
}

std::size_t SealedFontFace::held_bytes() noexcept {
    const std::size_t bytes = sealed_face_bytes.load(std::memory_order_relaxed);
    return bytes;
}

std::span<const std::byte> SealedFontFace::bytes() const noexcept {
    const std::span<const std::byte> bytes(storage_, size_bytes_);
    return bytes;
}

void SealedFontFace::adopt_typeface(std::unique_ptr<ProgramTypeface> typeface) noexcept {
    typeface_ = std::move(typeface);
}

const ProgramTypeface* SealedFontFace::typeface() const noexcept { return typeface_.get(); }

FontFaceLoad::FontFaceLoad(State state) noexcept : state_(std::move(state)) {}

FontFaceLoad FontFaceLoad::loaded(std::shared_ptr<const SealedFontFace> face) {
    if (!face) {
        throw std::invalid_argument("FontFaceLoad::loaded needs a face");
    }
    FontFaceLoad result(State(std::in_place_index<0>, std::move(face)));
    return result;
}

FontFaceLoad FontFaceLoad::failed(FontSetError error) noexcept {
    FontFaceLoad result(State(std::in_place_index<1>, error));
    return result;
}

bool FontFaceLoad::accepted() const noexcept {
    const bool accepted = std::holds_alternative<std::shared_ptr<const SealedFontFace>>(state_);
    return accepted;
}

const std::shared_ptr<const SealedFontFace>* FontFaceLoad::face() const noexcept {
    const std::shared_ptr<const SealedFontFace>* face =
        std::get_if<std::shared_ptr<const SealedFontFace>>(&state_);
    return face;
}

std::optional<FontSetError> FontFaceLoad::error() const noexcept {
    const FontSetError* error = std::get_if<FontSetError>(&state_);
    if (error == nullptr) {
        return std::nullopt;
    }
    return *error;
}

// One face's or group's once gate: open (nothing done, or the last try threw), running
// (one thread reads or decodes), done. The running thread is the only one that reads or
// decodes; a request finding it running waits on the word for that face or group alone.
struct BundledFontSet::OnceGate final : public gui_forms::LibraryAllocated {
    stxlib::AtomicWord state{gate_open};
};

// One face: its gate (a directory set's read), the claim of its result (1 once a thread
// writes it), the result, and the pointer to it, published with release once written.
struct BundledFontSet::FaceSlot final {
    OnceGate gate{};
    stxlib::AtomicWord claim{};
    std::optional<FontFaceLoad> value{};
    std::atomic<const FontFaceLoad*> published{nullptr};
};

namespace {

// True when the caller is to run the gate's work (it then finishes the gate or opens it
// again, GateRun); false once the work is done.
bool enter_gate(stxlib::AtomicWord& state) noexcept {
    for (;;) {
        std::uint32_t seen = state.load(stxlib::MemoryOrder::acquire);
        if (seen == gate_done) {
            return false;
        }
        if (seen == gate_open) {
            if (state.compare_exchange(seen, gate_running, stxlib::MemoryOrder::acquire,
                                       stxlib::MemoryOrder::acquire)) {
                return true;
            }
            continue;
        }
        // stxc-wait: lock the running thread's read or decode ends it (GateRun finishes or reopens the gate, also on unwinding)
        static_cast<void>(state.wait(gate_running, stxlib::MemoryOrder::acquire));
    }
}

// enter_gate without the wait: true when the caller is to run the gate's work; false when it
// is done or another thread is running it (that thread finishes it).
bool try_enter_gate(stxlib::AtomicWord& state) noexcept {
    std::uint32_t seen = gate_open;
    const bool entered =
        state.compare_exchange(seen, gate_running, stxlib::MemoryOrder::acquire, stxlib::MemoryOrder::acquire);
    return entered;
}

// The claim word of a crew step: its generation (high 16 bits), its call count (8 bits) and
// the next call (low 8 bits), one word, so a claim checks the count of its own step.
constexpr std::uint32_t crew_generation_shift = 16U;
constexpr std::uint32_t crew_count_shift = 8U;
constexpr std::uint32_t crew_field_mask = 0xffU;
constexpr std::uint32_t crew_generation_mask = 0xffffU;
static_assert(stx_fontpack::kMaxWorkers <= crew_field_mask, "a crew step's call count fits its 8 bits");

// Claims and runs the calls of the step of `generation` while any is left.
void run_crew_calls(CoreDecodeCrew& crew, const std::uint32_t generation) noexcept {
    const std::uint32_t tag = (generation & crew_generation_mask) << crew_generation_shift;
    for (;;) {
        std::uint32_t word = crew.claim.load(stxlib::MemoryOrder::acquire);
        if ((word & (crew_generation_mask << crew_generation_shift)) != tag) {
            return;
        }
        const std::uint32_t calls = (word >> crew_count_shift) & crew_field_mask;
        const std::uint32_t call = word & crew_field_mask;
        if (call >= calls) {
            return;
        }
        if (!crew.claim.compare_exchange(word, word + 1U, stxlib::MemoryOrder::acquire_release,
                                         stxlib::MemoryOrder::acquire)) {
            continue;
        }
        // The claim succeeded on this step's word, so the step is this generation's: the leader
        // publishes the next (step, then claim, with release) only after every call finished.
        const stx_fontpack::WorkerTask& step = *crew.step.load(std::memory_order_acquire);
        (*step.run)(step.context, call);
        const std::uint32_t done = crew.finished.fetch_add(1U, stxlib::MemoryOrder::acquire_release) + 1U;
        if (done == calls) {
            crew.finished.notify_all();
        }
    }
}

// stx_fontpack's Executor::run_workers over a crew (the leader's side): publishes the step,
// runs calls with the helpers, and returns once every call has. It waits only for calls a
// helper claimed, which run to their end without waiting (stx_fontpack/runtime.hpp).
void run_crew_step(void* const context, const stx_fontpack::WorkerTask& task) {
    CoreDecodeCrew& crew = *static_cast<CoreDecodeCrew*>(context);
    const std::uint32_t calls = std::min<std::uint32_t>(task.worker_count, stx_fontpack::kMaxWorkers);
    if (calls == 0U) {
        return;
    }
    // 1 to 65535: 0 is a helper's "nothing seen yet", and the tag holds 16 bits.
    std::uint32_t generation = (crew.generation.load(stxlib::MemoryOrder::relaxed) + 1U) & crew_generation_mask;
    if (generation == 0U) {
        generation = 1U;
    }
    crew.step.store(&task, std::memory_order_release);
    crew.finished.store(0U, stxlib::MemoryOrder::release);
    crew.claim.store((generation << crew_generation_shift) | (calls << crew_count_shift), stxlib::MemoryOrder::release);
    crew.generation.store(generation, stxlib::MemoryOrder::release);
    crew.generation.notify_all();
    run_crew_calls(crew, generation);
    std::uint32_t done = crew.finished.load(stxlib::MemoryOrder::acquire);
    while (done != calls) {
        // stxc-wait: lock a helper's claimed call ends it (a step's calls never wait; the helper counts it finished and notifies)
        done = crew.finished.wait(done, stxlib::MemoryOrder::acquire);
    }
}

// Ends a crew on every path out of the leader: its helpers return.
class CrewEnd final {
public:
    explicit CrewEnd(CoreDecodeCrew& crew) noexcept : crew_(&crew) {}
    CrewEnd(const CrewEnd&) = delete;
    CrewEnd& operator=(const CrewEnd&) = delete;
    CrewEnd(CrewEnd&&) = delete;
    CrewEnd& operator=(CrewEnd&&) = delete;
    ~CrewEnd() {
        (*crew_).generation.store(CoreDecodeCrew::crew_ended, stxlib::MemoryOrder::release);
        (*crew_).generation.notify_all();
    }

private:
    CoreDecodeCrew* crew_;
};

// No ManagedThread run is taken while one is open: a killed run's frames are skipped, not
// unwound, so a run taken inside a gate would leave it running, and every later request would
// wait for ever. Opened before the gate is entered and closed after it is finished or opened
// again, so a condemned run ends its gate first and is taken at its next safe point. Its owner
// never waits for that: a run condemned at no safe point is let go at once (stxlib/
// managed_thread.hpp). The work inside is finite: a file read, or decode steps whose calls
// never wait for one another. STXlib names the scope for a foreign library's locks; a gate is
// one more lock it cannot see or break.
using GateHold = stxlib::ForeignLockScope;

// A gate the caller entered, under a GateHold: opened again if the work unwinds (the next
// request tries again), finished by name once the work is kept.
class GateRun final {
public:
    explicit GateRun(stxlib::AtomicWord& state) noexcept : state_(&state) {}
    GateRun(const GateRun&) = delete;
    GateRun& operator=(const GateRun&) = delete;
    // The gate is ended once, by the run that entered it.
    GateRun(GateRun&&) = delete;
    GateRun& operator=(GateRun&&) = delete;
    ~GateRun() {
        if (finished_) {
            return;
        }
        (*state_).store(gate_open, stxlib::MemoryOrder::release);
        (*state_).notify_all();
    }
    void finish() noexcept {
        finished_ = true;
        (*state_).store(gate_done, stxlib::MemoryOrder::release);
        (*state_).notify_all();
    }

private:
    stxlib::AtomicWord* state_;
    bool finished_{};
};

} // namespace

BundledFontSet::BundledFontSet(std::filesystem::path directory, const SealedPageFunctions& pages)
    : BundledFontSet(std::move(directory), bundled_face_manifest(), pages) {}

BundledFontSet::BundledFontSet(std::filesystem::path directory,
                               std::span<const BundledFaceRecord> manifest,
                               const SealedPageFunctions& pages)
    : directory_(std::move(directory)), manifest_(manifest), pages_(pages) {
    if (pages_.reserve == nullptr || pages_.seal == nullptr || pages_.release == nullptr) {
        throw std::invalid_argument("BundledFontSet needs reserve, seal and release");
    }
    digests_.reserve(manifest_.size());
    for (const BundledFaceRecord& record : manifest_) {
        if (record.size_bytes == 0U || record.size_bytes > maximum_bundled_face_bytes) {
            throw std::invalid_argument("bundled face size outside 1 byte to 64 MiB");
        }
        Sha256Digest digest{};
        if (!parse_sha256_hex(std::span<const char>(record.sha256_hex.data(), record.sha256_hex.size()),
                              digest)) {
            throw std::invalid_argument("bundled face digest is not 64 hexadecimal digits");
        }
        digests_.push_back(digest);
    }
    faces_ = std::make_unique<FaceSlot[]>(manifest_.size());
}

BundledFontSet::BundledFontSet(std::span<const std::byte> pack, const SealedPageFunctions& pages)
    : BundledFontSet(pack, bundled_face_manifest(), pages) {}

BundledFontSet::BundledFontSet(std::span<const std::byte> pack, std::span<const BundledFaceRecord> manifest,
                               const SealedPageFunctions& pages)
    : BundledFontSet(std::filesystem::path{}, manifest, pages) {
    pack_set_ = true;
    pack_ = pack;
    index_ = std::make_unique<stx_fontpack::PackIndex>();
    pack_fonts_.assign(manifest_.size(), no_pack_font);
    group_gates_ = std::make_unique<OnceGate[]>(stx_fontpack::kMaxGroups);
    pack_opened_ = stx_fontpack::pack_open(pack_, *index_);
    if (!pack_opened_) {
        if (stx_fontpack::pack_format(pack_) == stx_fontpack::kPackOtherVersion) {
            record_pack_refusal("GUI.Forms: the font pack was written by another version of the packer (this "
                                "loader reads format 3, FPK3), so no bundled face is drawn. Rebuild the pack.");
            return;
        }
        record_pack_refusal("GUI.Forms: the font pack does not open (it is damaged or truncated), so no bundled "
                            "face is drawn.");
        return;
    }
    // Each manifest face's font in the pack, by name; the first match, as the loader finds it.
    for (std::size_t index = 0; index < manifest_.size(); ++index) {
        for (std::uint32_t font = 0U; font < (*index_).font_count; ++font) {
            const stx_fontpack::PackFont& packed = (*index_).fonts[font];
            const std::string_view name(packed.name, packed.name_length);
            if (name != manifest_[index].file_name) {
                continue;
            }
            pack_fonts_[index] = font;
            break;
        }
    }
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // The start-up check: every group is decoded now, so each face's CRC-32C is checked before
    // the first window draws, and a refusal fails fast (record_pack_refusal). The decoded faces
    // are kept, as a later request would keep them.
    for (std::uint32_t group = 0U; group < (*index_).group_count; ++group) {
        decode_group_once(group);
    }
    eager_claimed_.store(1U, std::memory_order_relaxed);
#endif
}

// Out of line: the pack index is complete only here.
BundledFontSet::~BundledFontSet() = default;

FontFaceLoad BundledFontSet::face(std::string_view file_name) {
    const std::optional<std::size_t> position = manifest_position(file_name);
    if (!position) {
        const FontFaceLoad unknown = FontFaceLoad::failed(FontSetError::unknown_face);
        return unknown;
    }
    // A face the pack leaves to the page (browser builds) is kept only once it has arrived:
    // not_fetched_yet is answered without keeping it, so a later request asks again.
    if (pack_set_ && pack_opened_ && pack_fonts_[*position] == no_pack_font &&
        faces_[*position].published.load(std::memory_order_acquire) == nullptr) {
        const ProcessMemoryScope process;
        FontFaceLoad answered = load_from_page(*position);
        if (answered.error() == FontSetError::not_fetched_yet) {
            return answered;
        }
        keep(*position, std::move(answered));
    }
    FontFaceLoad copy = result_of(*position);
    return copy;
}

const FontFaceLoad& BundledFontSet::result_of(const std::size_t index) {
    FaceSlot& slot = faces_[index];
    // The fast path: a face already kept, one acquire load, no lock.
    const FontFaceLoad* kept = slot.published.load(std::memory_order_acquire);
    if (kept != nullptr) {
        return *kept;
    }
    if (pack_set_) {
        // A pack set's first request of any face decodes the eager groups, which may answer
        // this one too; another request meanwhile goes on to its own face's group.
        std::uint32_t unclaimed = 0U;
        if (eager_claimed_.compare_exchange_strong(unclaimed, 1U, std::memory_order_acq_rel,
                                                   std::memory_order_relaxed)) {
            decode_eager_groups();
        }
        kept = slot.published.load(std::memory_order_acquire);
        if (kept != nullptr) {
            return *kept;
        }
        load_from_pack(index);
    } else {
        const GateHold hold;
        if (enter_gate(slot.gate.state)) {
            // The set outlives any run (shared_bundled_font_set), and so do its faces.
            const ProcessMemoryScope process;
            GateRun run(slot.gate.state);
            keep(index, load(index));
            run.finish();
        }
    }
    kept = slot.published.load(std::memory_order_acquire);
    // Every path above keeps a result before it opens or finishes the gate it held; a gate
    // finished means kept.
    if (kept == nullptr) {
        gui_forms::detail::fail_fast("bundled_font_set.unkept_face", "a face's gate finished with no result kept");
    }
    return *kept;
}

void BundledFontSet::keep(const std::size_t index, FontFaceLoad result) {
    FaceSlot& slot = faces_[index];
    std::uint32_t seen = 0U;
    if (slot.claim.compare_exchange(seen, 1U, stxlib::MemoryOrder::acquire, stxlib::MemoryOrder::acquire)) {
        slot.value.emplace(std::move(result));
        slot.published.store(&*slot.value, std::memory_order_release);
        slot.claim.store(2U, stxlib::MemoryOrder::release);
        slot.claim.notify_all();
        return;
    }
    // Another group's decode keeps it: its result stands, published before this returns.
    while (seen == 1U) {
        // stxc-wait: lock the keeper's store of one result ends it (emplace, publish, store 2; nothing in between waits)
        seen = slot.claim.wait(1U, stxlib::MemoryOrder::acquire);
    }
}

std::size_t BundledFontSet::loaded_face_count() const {
    std::size_t count = 0;
    for (std::size_t index = 0; index < manifest_.size(); ++index) {
        const FontFaceLoad* kept = faces_[index].published.load(std::memory_order_acquire);
        if (kept != nullptr && (*kept).accepted()) {
            ++count;
        }
    }
    return count;
}

std::uint64_t BundledFontSet::loaded_bytes() const {
    std::uint64_t total = 0;
    for (std::size_t index = 0; index < manifest_.size(); ++index) {
        const FontFaceLoad* kept = faces_[index].published.load(std::memory_order_acquire);
        if (kept == nullptr) {
            continue;
        }
        const std::shared_ptr<const SealedFontFace>* face = (*kept).face();
        if (face != nullptr) {
            total += (*(*face)).bytes().size();
        }
    }
    return total;
}

std::size_t BundledFontSet::decoded_group_count() const {
    const std::size_t count = decoded_groups_.load(std::memory_order_acquire);
    return count;
}

std::optional<std::size_t> BundledFontSet::manifest_position(std::string_view file_name) const noexcept {
    for (std::size_t index = 0; index < manifest_.size(); ++index) {
        if (manifest_[index].file_name == file_name) {
            return index;
        }
    }
    return std::nullopt;
}

// The face at `index` from its pack group, decoding the group through its gate if it has
// not been. A face the pack does not hold is unreadable here (face() first asks the page for
// it where the build leaves the fallback faces to the site, load_from_page); a face of a
// refused group, or of a pack that did not open, is pack_refused (refuse_group kept that
// result).
void BundledFontSet::load_from_pack(std::size_t index) {
    if (!pack_opened_) {
        keep(index, FontFaceLoad::failed(FontSetError::pack_refused));
        return;
    }
    const std::uint32_t font = pack_fonts_[index];
    if (font == no_pack_font) {
        keep(index, FontFaceLoad::failed(FontSetError::unreadable));
        return;
    }
    decode_group_once((*index_).fonts[font].group);
    // Not reached for a pack that opened: every font of a decoded group is kept.
    if (faces_[index].published.load(std::memory_order_acquire) == nullptr) {
        keep(index, FontFaceLoad::failed(FontSetError::unreadable));
    }
}

// A browser build that leaves the fallback faces out of the pack
// (GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND) asks the page for one,
// gui_forms/fonts/<file>, the first time text needs a character only it
// covers (its coverage table says so without the face). The request never
// waits: the page fetches and retries on its own timers, and until the face
// has arrived the answer is not_fetched_yet, which face() does not keep, so
// the text draws missing-glyph boxes for now. The arrival lays every window
// out again (page_files.hpp), and the text, shaped again, asks again and
// gets the face. The bytes are checked against the manifest's size and
// SHA-256 as a directory's face is, then sealed; bytes that fail are
// refused to the page, which fetches the file again after a back-off.
// Every other build: unreadable.
FontFaceLoad BundledFontSet::load_from_page(std::size_t index) const {
#if defined(GUI_FORMS_FALLBACK_FONTS_ON_DEMAND)
    const BundledFaceRecord& record = manifest_[index];
    std::string path = "gui_forms/fonts/";
    path.append(record.file_name);
    const PageFileAnswer answer = request_page_file(path);
    if (answer.status == PageFileStatus::pending) {
        return FontFaceLoad::failed(FontSetError::not_fetched_yet);
    }
    if (answer.status != PageFileStatus::arrived) {
        return FontFaceLoad::failed(FontSetError::unreadable);
    }
    const std::vector<std::byte>& fetched = answer.bytes;
    if (fetched.size() != record.size_bytes) {
        report_unusable_page_file(path, "its size is not the manifest's");
        return FontFaceLoad::failed(FontSetError::not_fetched_yet);
    }
    const std::span<const std::uint8_t> read(stxlib::byte_view<const std::uint8_t>(fetched.data()), fetched.size());
    if (sha256(read) != digests_[index]) {
        report_unusable_page_file(path, "its SHA-256 is not the manifest's");
        return FontFaceLoad::failed(FontSetError::not_fetched_yet);
    }
    FontFaceLoad sealed = seal_copy(index, read.data(), read.size());
    return sealed;
#else
    static_cast<void>(index);
    return FontFaceLoad::failed(FontSetError::unreadable);
#endif
}

void BundledFontSet::decode_core_faces(const CancellationFlag& cancellation) {
    if (!pack_set_) {
        for (const BundledFaceUse& use : face_uses) {
            if (cancellation.requested()) {
                return;
            }
            if (!use.required) {
                continue;
            }
            const std::optional<std::size_t> position = manifest_position(use.file_name);
            if (position) {
                static_cast<void>(result_of(*position));
            }
        }
        return;
    }
    if (!pack_opened_) {
        return;
    }
    std::uint32_t unclaimed = 0U;
    if (!eager_claimed_.compare_exchange_strong(unclaimed, 1U, std::memory_order_acq_rel, std::memory_order_relaxed)) {
        return;
    }
    for (std::uint32_t group = 0U; group < (*index_).group_count; ++group) {
        if (cancellation.requested()) {
            return;
        }
        if (!(*index_).groups[group].eager) {
            continue;
        }
        decode_group_once(group);
    }
}

void BundledFontSet::lead_core_decode(CoreDecodeCrew& crew, const CancellationFlag& cancellation) {
    const CrewEnd end(crew);
    if (!pack_set_) {
        decode_core_faces(cancellation);
        return;
    }
    if (!pack_opened_) {
        return;
    }
    std::uint32_t unclaimed = 0U;
    if (!eager_claimed_.compare_exchange_strong(unclaimed, 1U, std::memory_order_acq_rel, std::memory_order_relaxed)) {
        return;
    }
    for (std::uint32_t group = 0U; group < (*index_).group_count; ++group) {
        if (cancellation.requested()) {
            return;
        }
        if (!(*index_).groups[group].eager) {
            continue;
        }
        static_cast<void>(decode_group_if_free(group, crew));
    }
}

void BundledFontSet::help_core_decode(CoreDecodeCrew& crew) noexcept {
    std::uint32_t seen = 0U;
    for (;;) {
        // stxc-wait: lock the leader's next step or its end ends it (CrewEnd ends the crew on every path out of lead_core_decode)
        seen = crew.generation.wait(seen, stxlib::MemoryOrder::acquire);
        if (seen == CoreDecodeCrew::crew_ended) {
            return;
        }
        run_crew_calls(crew, seen);
    }
}

std::uint32_t BundledFontSet::core_decode_helpers() noexcept {
    const std::uint32_t workers = decode_workers();
    return workers - 1U;
}

void BundledFontSet::decode_eager_groups() {
    if (!pack_opened_) {
        return;
    }
    for (std::uint32_t group = 0U; group < (*index_).group_count; ++group) {
        if (!(*index_).groups[group].eager) {
            continue;
        }
        decode_group_once(group);
    }
}

// Decodes `group` through its gate: once, by the first request; a request meanwhile waits
// for this group alone.
void BundledFontSet::decode_group_once(const std::uint32_t group) {
    OnceGate& gate = group_gates_[group];
    const GateHold hold;
    if (!enter_gate(gate.state)) {
        return;
    }
    GateRun run(gate.state);
    decode_group(group);
    run.finish();
}

bool BundledFontSet::decode_group_if_free(const std::uint32_t group, CoreDecodeCrew& crew) {
    OnceGate& gate = group_gates_[group];
    const GateHold hold;
    if (!try_enter_gate(gate.state)) {
        return false;
    }
    GateRun run(gate.state);
    decode_group_with(group, &crew);
    run.finish();
    return true;
}

void BundledFontSet::decode_group(const std::uint32_t group) { decode_group_with(group, nullptr); }

// Decodes `group` (its steps on the shared pool, or on `crew`, or in turn here), keeps a
// sealed copy of every manifest face in it and gives the decoded storage back, so the set
// holds each face once. A refusal refuses every manifest face of the group and is recorded.
void BundledFontSet::decode_group_with(const std::uint32_t group, CoreDecodeCrew* const crew) {
    // The set outlives any run (shared_bundled_font_set), and so do its faces.
    const ProcessMemoryScope process;
    decoded_groups_.fetch_add(1U, std::memory_order_acq_rel);
    stx_fontpack::Executor executor = stx_fontpack::serial_executor();
    const std::uint32_t workers = decode_workers();
    if (workers > 1U) {
        executor.run_workers = crew != nullptr ? &run_crew_step : &run_pool_workers;
        executor.context = crew;
        executor.worker_count = workers;
    }
    DecodedGroup decoded;
    const stx_fontpack::Allocator allocator = stx_fontpack::standard_allocator();
    if (!stx_fontpack::pack_load_group(*index_, group, allocator, executor, decoded.group)) {
        // stx_fontpack's name table is in its own unit: checked here.
        const char* const reason = stx_fontpack::refusal_name(decoded.group.refusal);
        refuse_group(group, reason != nullptr ? std::string_view(reason) : std::string_view("refused"));
        return;
    }
    for (std::uint32_t font = 0U; font < decoded.group.font_count; ++font) {
        const stx_fontpack::LoadedFont& loaded = decoded.group.fonts[font];
        const std::string_view name(loaded.name, loaded.name_length);
        const std::optional<std::size_t> position = manifest_position(name);
        // A packed font the manifest does not list is never asked for.
        if (!position) {
            continue;
        }
        if (faces_[*position].published.load(std::memory_order_acquire) != nullptr) {
            continue;
        }
        keep(*position, seal_copy(*position, loaded.data, loaded.size));
    }
}

void BundledFontSet::refuse_group(std::uint32_t group, std::string_view reason) {
    const stx_fontpack::PackGroup& refused = (*index_).groups[group];
    std::string text = "GUI.Forms: the font pack's group ";
    text.append(refused.name, refused.name_length);
    text.append(" is refused (");
    text.append(reason);
    text.append("), so its faces draw as missing:");
    std::size_t listed{};
    for (std::size_t index = 0; index < manifest_.size(); ++index) {
        const std::uint32_t font = pack_fonts_[index];
        if (font == no_pack_font || (*index_).fonts[font].group != group) {
            continue;
        }
        keep(index, FontFaceLoad::failed(FontSetError::pack_refused));
        text.append(listed == 0U ? " " : ", ");
        text.append(manifest_[index].file_name);
        ++listed;
    }
    text.append(".");
    record_pack_refusal(text);
}

// Copies one decoded face into sealed pages, once its size matches the manifest's (its bytes
// already matched the pack's CRC-32C). The pages are released on every failure.
FontFaceLoad BundledFontSet::seal_copy(std::size_t index, const std::uint8_t* data, std::size_t size_bytes) const {
    const BundledFaceRecord& record = manifest_[index];
    if (size_bytes != record.size_bytes) {
        return FontFaceLoad::failed(FontSetError::size_mismatch);
    }
    PageReservation reservation(pages_, size_bytes);
    if (reservation.storage() == nullptr) {
        return FontFaceLoad::failed(FontSetError::page_failure);
    }
    std::memcpy(reservation.storage(), data, size_bytes);
    if (!(*pages_.seal)(reservation.storage(), size_bytes)) {
        return FontFaceLoad::failed(FontSetError::page_failure);
    }
    std::shared_ptr<SealedFontFace> sealed =
        gui_forms::detail::make_library_shared<SealedFontFace>(pages_, reservation.storage(), size_bytes);
    reservation.disown();
    // The program's typeface of the face, registered while the face lives
    // (program_typefaces.hpp). A face STXlib refuses has none, and the
    // executors drawing it fail as they would opening it themselves; a full
    // registration table leaves them opening their own.
    std::unique_ptr<ProgramTypeface> typeface = open_program_typeface((*sealed).bytes(), 0U);
    if (typeface) {
        const ProgramTypeface& registered = *typeface;
        (*sealed).adopt_typeface(std::move(typeface));
        const std::shared_ptr<const void> owner = sealed;
        static_cast<void>(register_program_typeface((*sealed).bytes(), 0U, owner, registered));
    }
    std::shared_ptr<const SealedFontFace> face = std::move(sealed);
    FontFaceLoad result = FontFaceLoad::loaded(std::move(face));
    return result;
}

// Reads, checks and seals one face. Nothing is handed out unless every step succeeds; the
// pages are released on every failure.
FontFaceLoad BundledFontSet::load(std::size_t index) const {
    const BundledFaceRecord& record = manifest_[index];
    const std::filesystem::path path = directory_ / std::filesystem::path(record.file_name);
    // The file must be a regular file of the manifest's size, which the constructor bounded,
    // before anything is reserved for it.
    const std::optional<std::uint64_t> file_bytes = platform::regular_file_bytes(path);
    if (!file_bytes.has_value()) {
        return FontFaceLoad::failed(FontSetError::unreadable);
    }
    if (*file_bytes != record.size_bytes) {
        return FontFaceLoad::failed(FontSetError::size_mismatch);
    }
    const std::size_t size_bytes = static_cast<std::size_t>(record.size_bytes);

    stxlib::OperationResult<stxlib::File> opened = platform::open_file(path, stxlib::FileMode::read);
    if (opened.failed()) {
        return FontFaceLoad::failed(FontSetError::unreadable);
    }
    stxlib::File& file = *opened.value();
    PageReservation reservation(pages_, size_bytes);
    if (reservation.storage() == nullptr) {
        return FontFaceLoad::failed(FontSetError::page_failure);
    }
    if (!platform::read_exactly_at(file, 0, reservation.storage(), size_bytes)) {
        return FontFaceLoad::failed(FontSetError::unreadable);
    }

    const std::span<const std::uint8_t> read(
        stxlib::byte_view<const std::uint8_t>(reservation.storage()), size_bytes);
    if (sha256(read) != digests_[index]) {
        return FontFaceLoad::failed(FontSetError::digest_mismatch);
    }
    if (!(*pages_.seal)(reservation.storage(), size_bytes)) {
        return FontFaceLoad::failed(FontSetError::page_failure);
    }
    // The face adopts the pages only once it exists; if make_shared throws, the reservation
    // still releases them.
    std::shared_ptr<SealedFontFace> sealed =
        gui_forms::detail::make_library_shared<SealedFontFace>(pages_, reservation.storage(), size_bytes);
    reservation.disown();
    // The program's typeface of the face, registered while the face lives
    // (program_typefaces.hpp). A face STXlib refuses has none, and the
    // executors drawing it fail as they would opening it themselves; a full
    // registration table leaves them opening their own.
    std::unique_ptr<ProgramTypeface> typeface = open_program_typeface((*sealed).bytes(), 0U);
    if (typeface) {
        const ProgramTypeface& registered = *typeface;
        (*sealed).adopt_typeface(std::move(typeface));
        const std::shared_ptr<const void> owner = sealed;
        static_cast<void>(register_program_typeface((*sealed).bytes(), 0U, owner, registered));
    }
    std::shared_ptr<const SealedFontFace> face = std::move(sealed);
    FontFaceLoad result = FontFaceLoad::loaded(std::move(face));
    return result;
}

} // namespace gui_forms::detail

namespace gui_forms {

std::string_view bundled_font_source_name(BundledFontSource source) noexcept {
    switch (source) {
    case BundledFontSource::none: return "none";
    case BundledFontSource::environment: return "environment";
    case BundledFontSource::source_tree: return "source_tree";
    case BundledFontSource::embedded_pack: return "embedded_pack";
    }
    return "none";
}

BundledFontDiagnostics bundled_font_diagnostics() noexcept {
    BundledFontDiagnostics result{};
    result.lookups = detail::font_lookups.load(std::memory_order_relaxed);
    result.lookups_without_source = detail::font_lookups_without_source.load(std::memory_order_relaxed);
    result.last_source = static_cast<BundledFontSource>(detail::last_font_source.load(std::memory_order_relaxed));
    result.fallback_faces_found = detail::fallback_faces_found.load(std::memory_order_relaxed);
    result.fallback_faces_expected = detail::fallback_faces_expected.load(std::memory_order_relaxed);
    result.pack_refusals = detail::font_pack_refusals.load(std::memory_order_relaxed);
    return result;
}

std::string bundled_font_refusal() {
    const stxlib::ScopedLock lock(detail::font_refusal_mutex());
    std::string copy = detail::font_refusal();
    return copy;
}

std::string bundled_font_notice() {
    const stxlib::ScopedLock lock(detail::font_refusal_mutex());
    std::string copy = detail::font_notice();
    return copy;
}

std::string bundled_font_pack_refusal() {
    const stxlib::ScopedLock lock(detail::font_refusal_mutex());
    std::string copy = detail::font_pack_refusal();
    return copy;
}

} // namespace gui_forms

// The runtime leg of the internal-allocation gate (tools/
// check_internal_allocations.py; owner, 2026-12-15: "anything internal is on
// our allocator"). A program that links GUI.Forms statically and does NOT
// opt in to the library allocator, as a third-party program would: every
// allocation GUI.Forms' own code still sends to the program's global
// operator new is a defect, except a value that crosses the public surface
// (a std type the program receives).
//
// This program replaces its own global operator new (a test program may; a
// library never does) with one that serves blocks from malloc and, for each
// call, records the call stack (stxlib::capture_stack_trace) into static
// storage, so recording allocates nothing. It builds the Gallery headless
// (make_gallery), selects every page, lays it out and paints it with a
// painter that draws nothing, then writes the records:
//
//   exe <path of this program>
//   slide 0x<the image's load slide>
//   alloc <bytes> 0x<return address> ...        innermost first
//   dropped <records that did not fit>
//
// tools/internal_allocations/trace_report.py symbolizes the addresses and
// applies the static leg's rule (tools/internal_allocations/rules.py).
//
//   gui_forms_internal_allocation_trace <trace file>
//   python3 -B tools/internal_allocations/trace_report.py <trace file>
//
// Under a sanitizer the program replaces nothing (the sanitizer owns
// operator new), writes no records and exits 0 with a note. Exit status 1
// when a page cannot be selected or the trace cannot be written.

#include "gallery.hpp"
#include "gallery_page_specs.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/window/window.hpp"

#include <stxlib/casts.hpp>
#include <stxlib/stack_trace.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <new>
#include <span>
#include <string_view>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <dlfcn.h>
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_HWADDRESS__)
#define GUI_FORMS_TRACE_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer) || \
    __has_feature(hwaddress_sanitizer)
#define GUI_FORMS_TRACE_SANITIZED 1
#else
#define GUI_FORMS_TRACE_SANITIZED 0
#endif
#else
#define GUI_FORMS_TRACE_SANITIZED 0
#endif

namespace internal_allocation_trace {

inline constexpr std::size_t record_frames = 32;
inline constexpr std::size_t record_capacity = 32768;

struct Record final {
    std::size_t bytes{0};
    std::size_t frame_count{0};
    std::array<stxlib::uptr, record_frames> frames{};
};

// Static storage, constant-initialised, so the first allocation of static
// initialisation can be recorded.
Record records[record_capacity]{};
std::atomic<std::size_t> next_record{0};
std::atomic<std::size_t> dropped_records{0};
std::atomic<bool> armed{true};
thread_local bool recording = false;

void record(const std::size_t bytes) noexcept {
    if (!armed.load(std::memory_order_relaxed) || recording) {
        return;
    }
    recording = true;
    const std::size_t index = next_record.fetch_add(1, std::memory_order_relaxed);
    if (index < record_capacity) {
        Record& slot = records[index];
        slot.bytes = bytes;
        const stxlib::MutableView<stxlib::uptr> frames(slot.frames.data(), slot.frames.size());
        slot.frame_count = stxlib::capture_stack_trace(frames);
    } else {
        dropped_records.fetch_add(1, std::memory_order_relaxed);
    }
    recording = false;
}

void* serve(const std::size_t bytes, const std::size_t alignment) noexcept {
    record(bytes);
    const std::size_t asked = bytes == 0 ? 1 : bytes;
    void* block = nullptr;
    if (alignment <= __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
        block = std::malloc(asked);
    } else if (posix_memalign(&block, alignment, asked) != 0) {
        block = nullptr;
    }
    return block;
}

void* serve_or_throw(const std::size_t bytes, const std::size_t alignment) {
    void* const block = serve(bytes, alignment);
    if (block == nullptr) {
        throw std::bad_alloc();
    }
    return block;
}

// The load slide of this program's image: the symbolizer reads unslid
// addresses.
stxlib::uptr image_slide() noexcept {
#if defined(__APPLE__)
    const stxlib::uptr slide = static_cast<stxlib::uptr>(_dyld_get_image_vmaddr_slide(0));
    return slide;
#else
    Dl_info info{};
    if (dladdr(stxlib::function_identity(&image_slide), &info) == 0) {
        return 0;
    }
    const stxlib::uptr slide = stxlib::address_value(info.dli_fbase);
    return slide;
#endif
}

// Draws nothing: the run exercises layout, recording and the paint pass's
// own allocations, not a renderer's.
class NullPainter final : public gui_forms::Painter {
public:
    void save() override {}
    void restore() override {}
    void translate(gui_forms::Point) override {}
    void clip_rect(gui_forms::Rect) override {}
    void fill_rect(gui_forms::Rect, gui_forms::Color) override {}
    void stroke_rect(gui_forms::Rect, gui_forms::Color, double) override {}
    void draw_line(gui_forms::Point, gui_forms::Point, gui_forms::Color, double) override {}
    void draw_text_utf8(gui_forms::Point, std::string_view, gui_forms::FontSpec, gui_forms::Color) override {}
    void draw_image(gui_forms::ImageId, gui_forms::Rect, double) override {}
};

std::int32_t exercise_program(const gui_forms::gallery::GalleryProgram program,
                              const std::span<const gui_forms::gallery::GalleryPageSpec> pages) {
    std::unique_ptr<gui_forms::Window> window = gui_forms::gallery::make_gallery(program);
    NullPainter painter;
    for (const gui_forms::gallery::GalleryPageSpec& page : pages) {
        if (!gui_forms::gallery::select_gallery_page(*window, page.id)) {
            static_cast<void>(std::fprintf(stderr, "internal allocation trace: page %.*s cannot be selected\n",
                                           static_cast<std::int32_t>(page.id.size()), page.id.data()));
            return 1;
        }
        (*window).perform_layout();
        static_cast<void>((*window).paint(painter));
    }
    return 0;
}

std::int32_t exercise_gallery() {
    const std::int32_t controls = exercise_program(gui_forms::gallery::GalleryProgram::controls,
                                                   gui_forms::gallery::gallery_controls_pages);
    if (controls != 0) {
        return controls;
    }
    const std::int32_t graphics = exercise_program(gui_forms::gallery::GalleryProgram::graphics,
                                                   gui_forms::gallery::gallery_graphics_pages);
    return graphics;
}

std::int32_t write_trace(const char* const path, const char* const program) {
    std::FILE* const out = std::fopen(path, "w");
    if (out == nullptr) {
        static_cast<void>(std::fprintf(stderr, "internal allocation trace: cannot write %s\n", path));
        return 1;
    }
    static_cast<void>(std::fprintf(out, "exe %s\nslide 0x%" PRIx64 "\n", program,
                                   static_cast<std::uint64_t>(image_slide())));
    std::size_t count = next_record.load(std::memory_order_relaxed);
    if (count > record_capacity) {
        count = record_capacity;
    }
    for (std::size_t index = 0; index < count; ++index) {
        const Record& slot = records[index];
        static_cast<void>(std::fprintf(out, "alloc %zu", slot.bytes));
        for (std::size_t frame = 0; frame < slot.frame_count; ++frame) {
            static_cast<void>(std::fprintf(out, " 0x%" PRIx64, static_cast<std::uint64_t>(slot.frames[frame])));
        }
        static_cast<void>(std::fputc('\n', out));
    }
    static_cast<void>(std::fprintf(out, "dropped %zu\n", dropped_records.load(std::memory_order_relaxed)));
    const std::int32_t closed = std::fclose(out);
    const std::int32_t status = closed == 0 ? 0 : 1;
    return status;
}

} // namespace internal_allocation_trace

#if !GUI_FORMS_TRACE_SANITIZED
void* operator new(const std::size_t bytes) {
    void* const block = internal_allocation_trace::serve_or_throw(bytes, __STDCPP_DEFAULT_NEW_ALIGNMENT__);
    return block;
}
void* operator new[](const std::size_t bytes) {
    void* const block = internal_allocation_trace::serve_or_throw(bytes, __STDCPP_DEFAULT_NEW_ALIGNMENT__);
    return block;
}
void* operator new(const std::size_t bytes, const std::align_val_t alignment) {
    void* const block = internal_allocation_trace::serve_or_throw(bytes, static_cast<std::size_t>(alignment));
    return block;
}
void* operator new[](const std::size_t bytes, const std::align_val_t alignment) {
    void* const block = internal_allocation_trace::serve_or_throw(bytes, static_cast<std::size_t>(alignment));
    return block;
}
void* operator new(const std::size_t bytes, const std::nothrow_t&) noexcept {
    void* const block = internal_allocation_trace::serve(bytes, __STDCPP_DEFAULT_NEW_ALIGNMENT__);
    return block;
}
void* operator new[](const std::size_t bytes, const std::nothrow_t&) noexcept {
    void* const block = internal_allocation_trace::serve(bytes, __STDCPP_DEFAULT_NEW_ALIGNMENT__);
    return block;
}
void* operator new(const std::size_t bytes, const std::align_val_t alignment, const std::nothrow_t&) noexcept {
    void* const block = internal_allocation_trace::serve(bytes, static_cast<std::size_t>(alignment));
    return block;
}
void* operator new[](const std::size_t bytes, const std::align_val_t alignment, const std::nothrow_t&) noexcept {
    void* const block = internal_allocation_trace::serve(bytes, static_cast<std::size_t>(alignment));
    return block;
}
void operator delete(void* const block) noexcept {
    std::free(block);
}
void operator delete[](void* const block) noexcept {
    std::free(block);
}
void operator delete(void* const block, std::size_t) noexcept {
    std::free(block);
}
void operator delete[](void* const block, std::size_t) noexcept {
    std::free(block);
}
void operator delete(void* const block, std::align_val_t) noexcept {
    std::free(block);
}
void operator delete[](void* const block, std::align_val_t) noexcept {
    std::free(block);
}
void operator delete(void* const block, std::size_t, std::align_val_t) noexcept {
    std::free(block);
}
void operator delete[](void* const block, std::size_t, std::align_val_t) noexcept {
    std::free(block);
}
void operator delete(void* const block, const std::nothrow_t&) noexcept {
    std::free(block);
}
void operator delete[](void* const block, const std::nothrow_t&) noexcept {
    std::free(block);
}
void operator delete(void* const block, std::align_val_t, const std::nothrow_t&) noexcept {
    std::free(block);
}
void operator delete[](void* const block, std::align_val_t, const std::nothrow_t&) noexcept {
    std::free(block);
}
#endif

namespace internal_allocation_trace {

std::int32_t run(const std::int32_t argc, char** const argv) {
    if (GUI_FORMS_TRACE_SANITIZED) {
        static_cast<void>(std::fprintf(stderr, "internal allocation trace: skipped under a sanitizer\n"));
        return 0;
    }
    const char* const path = argc > 1 ? argv[1] : "internal_allocation_trace.txt";
    const std::int32_t exercised = exercise_gallery();
    armed.store(false, std::memory_order_relaxed);
    if (exercised != 0) {
        return exercised;
    }
    const std::int32_t written = write_trace(path, argv[0]);
    return written;
}

} // namespace internal_allocation_trace

// The program's entry: a standard exception the run lets out (the Gallery's
// construction, a page that refuses) is reported and the program exits with
// failure, never std::terminate (STXC A5).
int main(const int argc, char** const argv) {
    try {
        return internal_allocation_trace::run(argc, argv);
    } catch (const std::exception& error) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "internal allocation trace: %s\n", error.what()));
        return EXIT_FAILURE;
    }
}

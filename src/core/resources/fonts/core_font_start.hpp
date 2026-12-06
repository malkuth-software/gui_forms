#pragma once

// The core fonts' start (owner, 2026-12-06: "by default the core fonts are to load up
// ASAP"). Application::create starts decoding the application's core faces (the font pack's
// eager groups, or a development directory's required faces) on a worker, so the decode
// overlaps the program's start (its theme compile, its windows' construction) instead of
// running on the UI thread during the first layout. The start is at a fixed point, create,
// never on first use; a face text asks for before the worker reaches it is decoded by the
// request, which waits only on that face's group while it is being decoded
// (BundledFontSet::decode_core_faces).
//
// The application library installs where the faces come from (the host's source, the same
// set its run then holds); without it (a program that links no host, tests) nothing starts
// and every face is decoded on its first request, as before.

#include "bundled_font_set.hpp"

#include "gui_forms/threading.hpp"

#include <memory>

namespace gui_forms::detail {

// The application's bundled font set as the host finds it (the run's own source), or null
// when there is none. UI thread.
using CoreFontSource = std::shared_ptr<BundledFontSet> (*)();

// Installs the source CoreFontStart::start reads; null removes it. Any thread.
void install_core_font_source(CoreFontSource source) noexcept;

// One application's core font start: the font set, held so the run that follows takes the
// same one (shared_bundled_font_set), and the worker decoding its core faces. Destroying it
// requests the worker's cancellation and waits for it: a group being decoded finishes, no
// later group starts (the wait rule: the work is ended before its join, with no timeout).
// A decode that throws leaves its group's gate open and is dropped with the worker; the
// next request for one of its faces decodes it again. UI thread.
class CoreFontStart final {
public:
    // The installed source's set with its core faces decoding on a worker, or null when no
    // source is installed, the source finds no fonts, or the platform has no threads.
    // Throws what starting a thread throws.
    [[nodiscard]] static std::unique_ptr<CoreFontStart> start();
    ~CoreFontStart();
    CoreFontStart(const CoreFontStart&) = delete;
    CoreFontStart& operator=(const CoreFontStart&) = delete;
    CoreFontStart(CoreFontStart&&) = delete;
    CoreFontStart& operator=(CoreFontStart&&) = delete;

private:
    explicit CoreFontStart(std::shared_ptr<BundledFontSet> fonts);
    static void decode(const CancellationFlag& cancellation, void* context);

    std::shared_ptr<BundledFontSet> fonts_;
    // Borrows fonts_: declared after it, so it is joined first.
    std::unique_ptr<Worker> worker_{};
};

} // namespace gui_forms::detail

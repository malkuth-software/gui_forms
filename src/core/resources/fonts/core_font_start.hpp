#pragma once

// The core fonts' start (owner, 2026-12-06: "by default the core fonts are to load up
// ASAP"). Application::create publishes the decode of the application's core faces (the font
// pack's eager groups, or a development directory's required faces) to the shared pool as one
// batch, a leader and its helpers sharing each parallel step of the decode across the workers
// (BundledFontSet::lead_core_decode), and returns at once (AtomicThreadPool::begin_shared), so
// the decode
// overlaps the program's start (its theme compile, its windows' construction) instead of
// running on the UI thread during the first layout. No thread blocks to coordinate it: the
// faces' and groups' once gates do the waiting. The start is at a fixed point, create, never
// on first use; a face text asks for before its group is decoded waits only on that group's
// gate, or decodes the group itself when the leader has not reached it (the leader then
// leaves that group to it, never waiting).
//
// The application library installs where the faces come from (the host's source, the same
// set its run then holds); without it (a program that links no host, tests) nothing starts
// and every face is decoded on its first request, as before.

#include "bundled_font_set.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "gui_forms/threading.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms::detail {

// The application's bundled font set as the host finds it (the run's own source), or null
// when there is none. UI thread.
using CoreFontSource = std::shared_ptr<BundledFontSet> (*)();

// Installs the source CoreFontStart::start reads; null removes it. Any thread.
void install_core_font_source(CoreFontSource source) noexcept;

// One application's core font start: the font set, held so the run that follows takes the
// same one (shared_bundled_font_set), and its open batch on the shared pool. `finish` (at
// Application::run, before the host's windows) and destruction end the batch on the thread
// that began it, the UI thread: destruction first requests cancellation, so tasks not yet
// started decode nothing and a group being decoded finishes (the wait rule: the work is ended
// before the wait, with no timeout). The UI thread's next shared-pool call also ends the
// batch first (begin_shared). A task's exception ends the process (fail-fast gate). UI thread.
class CoreFontStart final : public LibraryAllocated {
public:
    // The installed source's set with its core faces' decode published to the shared pool, or
    // null when no source is installed or the source finds no fonts. When the pool cannot take
    // the batch (held, shut down, a single processor), nothing is published and every face is
    // decoded on its first request.
    [[nodiscard]] static std::unique_ptr<CoreFontStart> start();
    ~CoreFontStart();
    CoreFontStart(const CoreFontStart&) = delete;
    CoreFontStart& operator=(const CoreFontStart&) = delete;
    CoreFontStart(CoreFontStart&&) = delete;
    CoreFontStart& operator=(CoreFontStart&&) = delete;

    // Waits for the published decode and gives the pool back; the set stays held.
    void finish() noexcept;

private:
    explicit CoreFontStart(std::shared_ptr<BundledFontSet> fonts);
    void publish();
    static void lead(void* context) noexcept;
    static void lead_decode(CoreFontStart& start);
    static void help(void* context) noexcept;

    std::shared_ptr<BundledFontSet> fonts_;
    CancellationFlag cancellation_{};
    CoreDecodeCrew crew_{};
    // Borrowed by the batch's tasks: filled before it begins.
    std::vector<AtomicTask> entries_{};
    SharedBatch batch_{};
};

} // namespace gui_forms::detail

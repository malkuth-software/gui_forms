#pragma once

#include <cstdint>

namespace gui_forms {
class ApplicationResources;
} // namespace gui_forms

namespace gui_forms::detail {

// Content that arrives after windows are shown (a page file, a font group):
// a change, so every window lays out again (retained mode: lay out on
// change, never per event or per frame).
//
// Each ApplicationResources registers itself on its UI thread for its life.
void register_content_arrival(ApplicationResources& resources);
void unregister_content_arrival(ApplicationResources& resources) noexcept;

// On a UI thread: every registered resources of this thread lays out its
// windows again (ApplicationResources::relayout_for_arrived_content). The
// window manager calls it when the host announces an arrival.
void announce_content_arrival();

// Advances with each announced arrival, before the windows lay out: a cache
// of shaped text keys on it (TextShapeEngine::face_revision), so text that
// drew a missing face is shaped again and asks for the face. Any thread.
[[nodiscard]] std::uint64_t content_arrival_generation() noexcept;

// The host's wake for an arrival, from any thread (the page's main thread on
// the web): it posts the announcement to the window manager's thread. Set
// once by the host; until then an arrival is only stored.
using ArrivalWake = void (*)() noexcept;
void set_content_arrival_wake(ArrivalWake wake) noexcept;
void wake_for_arrived_content() noexcept;

} // namespace gui_forms::detail

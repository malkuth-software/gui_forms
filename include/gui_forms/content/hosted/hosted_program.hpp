#pragma once

// A hosted program's link: the frame's end of a GUI.Forms program that runs
// as one document of a frame program, in a process of its own
// (docs/user/frame-programs.md). make_hosted_content with
// HostedContentOptions::role set to HostedRole::program returns it beside
// the program and its input.
//
// The program's primary window arrives as the content surface's frames, as
// hosted content's do; the link carries everything else:
//   - Its other windows (popups, menus, tooltips, owned windows, dialogs) as
//     layers: each has a LiveSurface the link fills from the program's
//     frames, and the frame shows it where the layer record places it
//     (HostedDocument: popups as frame popups, dialogs as sheets over the
//     document).
//   - Keys go to the program with a sequence number; a key the program left
//     unhandled comes back with its number (HostedKeyReturned), so the frame
//     resumes it where the forwarding stopped (the sub-surface input rule).
//     No key and no text is ever dropped: a program that stops reading is
//     ended as failed instead.
//   - The frame's environment (theme, document name, file roots, recovery
//     path) and its close queries.
//
// Threads: the sends may be called from any thread; take_events and the
// wake are the frame's UI thread's (the wake itself is called on the content
// worker's thread and may only post). Every record is validated on the
// worker before it is queued (hosted_protocol.hpp); a breach ends the
// program as `failed`, which ends only that document.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/content/hosted/hosted_protocol.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/live_surface/surface/live_surface.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gui_forms {

namespace detail {
struct HostedProgramState;
} // namespace detail

// One layer as the frame shows it. `bounds` is in logical units, relative
// to the document layer's top left. `surface` holds the layer's newest
// frame (empty until the first), shared with the link: it stays valid after
// the layer closes, so a popup being taken down can still be drawn.
struct GUI_FORMS_API HostedLayerView final {
    std::uint32_t layer{};
    std::uint32_t owner{};
    HostedLayerKind kind{HostedLayerKind::document};
    HostedLayerModality modality{HostedLayerModality::none};
    Rect bounds{};
    double scale{1.0};
    std::string title{};
    std::shared_ptr<LiveSurface> surface{};
};

// A layer opened (`opened`), or its place, kind or title changed.
struct GUI_FORMS_API HostedLayerPlaced final {
    HostedLayerView view{};
    bool opened{};
};

struct GUI_FORMS_API HostedLayerClosed final {
    std::uint32_t layer{};
};

// A layer's frame arrived (its surface holds it); the frame repaints the
// layer's view.
struct GUI_FORMS_API HostedLayerPainted final {
    std::uint32_t layer{};
};

// A key the frame sent that the program left unhandled.
struct GUI_FORMS_API HostedKeyReturned final {
    std::uint64_t sequence{};
    KeyEvent key{};
};

struct GUI_FORMS_API HostedCloseAnswered final {
    std::uint64_t query{};
    bool allowed{};
};

using HostedProgramEvent =
    std::variant<HostedLayerPlaced, HostedLayerClosed, HostedLayerPainted, HostedKeyReturned, HostedCloseAnswered>;

// What a send did.
enum class HostedSendResult : std::uint8_t {
    sent,
    // The program is not running (not yet started, or ended): nothing to
    // send to. Not a loss: the frame's key handling goes on without it.
    not_connected,
    // Refused before sending: a record out of range (text over its limit).
    refused,
};

class GUI_FORMS_API HostedProgramLink final {
public:
    HostedProgramLink() noexcept = default;
    explicit HostedProgramLink(std::shared_ptr<detail::HostedProgramState> state) noexcept;

    [[nodiscard]] explicit operator bool() const noexcept { return state_ != nullptr; }

    // The frame's doorbell: called once whenever events arrive after the
    // last take_events, on the worker's thread. It may only post (a
    // WindowDispatcher::begin_invoke); null removes it.
    void set_wake(std::function<void()> wake);
    // Moves every queued event to `out` (appended), in arrival order, and
    // rearms the doorbell. UI thread.
    void take_events(std::vector<HostedProgramEvent>& out);
    // The layers open now, in opening order.
    [[nodiscard]] std::vector<HostedLayerView> layers() const;

    // The next key sequence number (1, 2, ...), unique for the link.
    [[nodiscard]] std::uint64_t next_key_sequence() noexcept;
    // A key for the program's active window.
    HostedSendResult send_key(std::uint64_t sequence, const KeyEvent& event);
    // Text for the program's active window (composing: an input method's
    // composition).
    HostedSendResult send_text(std::string_view text, bool composing);
    // A pointer event on `layer`, at `device_position` in the layer's device
    // pixels from its top left.
    HostedSendResult send_pointer(std::uint32_t layer, const PointerEvent& event, Point device_position);
    HostedSendResult send_focus(std::uint32_t layer, bool focused);
    // The frame closed `layer` (a click outside a popup, a sheet's close).
    HostedSendResult send_dismiss(std::uint32_t layer);
    HostedSendResult send_environment(const HostedEnvironmentRecord& record);
    // Asks whether the document may close; the answer arrives as
    // HostedCloseAnswered with `query`. Returns the query, 0 when not sent.
    [[nodiscard]] std::uint64_t send_close_query();

    // Whether the program's process is running and connected.
    [[nodiscard]] bool connected() const noexcept;

private:
    std::shared_ptr<detail::HostedProgramState> state_{};
};

} // namespace gui_forms

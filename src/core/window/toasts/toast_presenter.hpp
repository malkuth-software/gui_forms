#pragma once

#include "gui_forms/window.hpp"
#include "gui_forms/window/toasts/toasts.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::detail {

// The full-window layer a toast sits in: drawn on the overlay plane, never
// focused, and hit only through its content (the layer itself lets the
// pointer through to the window beneath).
class ToastLayer final : public Control {
public:
    explicit ToastLayer(StableId stable_id);
    [[nodiscard]] bool hit_test_local(Point point) const override;
};

// A window's one toast presenter (W-4; coordinator ruling: built on the
// ToolTipPresenter's pattern so that both move to lightweight Splash
// windows together in Part S). It places a caller's control subtree, the
// toast's content, in an overlay it owns, centred above the bottom edge of
// the client area, for a duration; it holds no host code and draws nothing
// itself.
//
// States: Idle, or Showing one toast (`showing_`), with a wake armed for
// its duration when it has one. A new toast replaces the one that shows.
//
// Held (WCAG 2.2.1, 2.2.2): while the pointer is over the toast, while
// focus (the keyboard's or assistive technology's, which moves the same
// focus) is inside it, while the window is inactive, or while assistive
// technology is active (PresentationSettings::assistive_technology_active),
// the duration does not run: the wake is dropped and the time left is
// kept, and the wake is armed again for that time when the last hold ends.
// So a reader's user never loses a toast to its timer: it stays until it
// is closed, replaced or acted on. The window reports the inputs a hold
// depends on (note_inputs) as they change, a presentation change among
// them; nothing polls.
//
// Placed clear of focus: centred above the client area's bottom edge,
// unless that covers the focused control, when it goes below the top edge
// instead.
//
// Every entry point runs on the window's UI thread. The dismissal event is
// raised last in each operation, after the state is complete, so a handler
// may show another toast.
class ToastPresenter final : public LibraryAllocated {
public:
    explicit ToastPresenter(Window& window) noexcept;
    ~ToastPresenter();
    ToastPresenter(const ToastPresenter&) = delete;
    ToastPresenter& operator=(const ToastPresenter&) = delete;
    ToastPresenter(ToastPresenter&&) = delete;
    ToastPresenter& operator=(ToastPresenter&&) = delete;

    // Window::show_toast; the window validated its arguments. Returns the
    // new toast's ID.
    std::uint64_t show(const Control::Ptr& owner, const Control::Ptr& content, std::chrono::milliseconds duration);
    // Closes the toast that shows when its content is `content`; false,
    // changing nothing, otherwise.
    bool dismiss(const Control& content, ToastDismissReason reason);
    void hide();
    // The client area changed size: the toast is placed again.
    void client_resized();
    // The pointer moved or left, focus moved, the window's activation
    // changed or assistive technology started or stopped: the hold is
    // decided again and, when `focus_moved`, the toast is placed clear of
    // the focused control.
    void note_inputs(bool focus_moved);
    // The layer of the toast that shows, the F6 region the window adds to
    // its own while a toast shows; null otherwise.
    [[nodiscard]] Control::Ptr focus_region() const noexcept;
    // Closes the toast without raising the event and drops the wake; the
    // window's destructor calls it first.
    void shutdown() noexcept;

    [[nodiscard]] bool visible() const noexcept;
    [[nodiscard]] Control::Ptr content() const noexcept;
    [[nodiscard]] std::uint64_t id() const noexcept;

private:
    // The layer, the content it holds and the overlay that shows them.
    // Closing (the destructor) disconnects the closed-event subscription,
    // then the overlay, then takes the content out of the layer, so that
    // the caller's control is detached and may be shown again.
    struct Overlay final : public LibraryAllocated {
    public:
        Overlay(std::shared_ptr<ToastLayer> layer_control, Control::Ptr content_control,
                OverlayToken overlay_token) noexcept;
        ~Overlay();
        Overlay(const Overlay&) = delete;
        Overlay& operator=(const Overlay&) = delete;
        Overlay(Overlay&&) = delete;
        Overlay& operator=(Overlay&&) = delete;

        std::shared_ptr<ToastLayer> layer;
        Control::Ptr content;
        OverlayToken token;
        SubscriptionToken closed;
    };
    struct Showing final {
        std::uint64_t id{};
        std::unique_ptr<Overlay> overlay{};
        // Whether the toast closes by itself (a duration above zero), and
        // the time it has left: counted down from its duration while no
        // hold stands, between `resumed` and the wake.
        bool timed{};
        std::chrono::milliseconds remaining{};
        FrameTime resumed{};
        bool held{};
    };

    // The wake's target: runs on the UI thread from the window's frame
    // schedule when the duration runs out.
    struct Wake final {
        ToastPresenter* presenter{};
        void operator()(FrameTime now) const;
    };
    // The overlay closed under the presenter (its owner left the window,
    // was hidden or was disposed).
    struct OverlayClosed final {
        ToastPresenter* presenter{};
        void operator()() const;
    };

    // Closes the toast that shows; returns its dismissal, or none when
    // nothing showed.
    [[nodiscard]] std::optional<ToastDismissal> close(ToastDismissReason reason);
    // Whether the pointer, focus, the window's inactivity or active
    // assistive technology holds the toast that shows.
    [[nodiscard]] bool hold_stands() const;
    // Starts or stops the hold to match hold_stands().
    void update_hold(FrameTime now);
    void arm(FrameTime now);
    void position();
    void raise(const std::optional<ToastDismissal>& dismissal);

    Window& window_;
    std::optional<Showing> showing_{};
    FrameRequestToken wake_{};
    std::uint64_t next_id_{1U};
};

} // namespace gui_forms::detail

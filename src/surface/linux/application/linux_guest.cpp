// The guest's X11 host (gui_forms/guest/guest_surface.hpp), built in a
// guest build only (GUI_FORMS_GUEST_BUILD).
//
// A guest's window is a child of the embedder's X11 window, on a
// connection of the guest's own to the embedder's display (Runtime's guest
// constructor), so that its events never enter the embedder's queue:
// - the loop is the embedder's (owner, 2026-12-21: "No private X11 thread.
//   No nested event loops. No assumption of application ownership."):
//   through GuestLoop, the guest's connection and wake pipe are watched and
//   its one timer asks for the next deadline; or the embedder calls pump()
//   once per idle turn (GuestOptions::pumped). Each turn is
//   Runtime::guest_step, which never waits. With neither, attach refuses;
// - paint first: the window is mapped by the first-frame gate once its
//   first frame is in the raster (NativeWindow::advance_first_show);
// - an unhandled key that types no text goes to the parent window
//   (NativeWindow::handle, XSendEvent), and a press takes the keyboard;
// - no signal handler, no desktop bus, no accessibility bridge (a later
//   stage), no locale modifiers, no environment read.
//
// Detach unmaps the window and moves it to the root (unmapped, so no
// window manager manages it); attach moves it under the new parent and
// maps it again (shown before: at once). A window destroyed with its
// parent (the embedder destroyed the parent before detach) is closed, and
// attach answers surface_lost.

#include "linux_host_internal.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../host/guest/guest_host.hpp"

#include <X11/Xlib.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms::host::linux_detail {
namespace {

const GuestX11Parent* x11_parent(const GuestParent& parent) noexcept {
    const GuestX11Parent* const x11 = std::get_if<GuestX11Parent>(&parent);
    if (x11 == nullptr || (*x11).window == 0U || (*x11).display == nullptr) {
        return nullptr;
    }
    return x11;
}

class LinuxGuestHost final : public gui_forms::detail::GuestHost {
public:
    LinuxGuestHost(const GuestX11Parent& parent, const GuestOptions& options)
        : runtime_(RuntimeGuest{static_cast<Display*>(parent.display), static_cast<::Window>(parent.window)}),
          loop_(options.loop), pumped_(options.pumped), ceiling_(options.first_frame_show_ceiling) {}
    ~LinuxGuestHost() override {
        stop_watching();
        if (window_) {
            (*window_).close(HostCloseReason::application, true);
            forget_window();
            window_.reset();
        }
    }
    LinuxGuestHost(const LinuxGuestHost&) = delete;
    LinuxGuestHost& operator=(const LinuxGuestHost&) = delete;

    // Makes the window for `model` at `size` and attaches its session; it
    // is mapped by the first-frame gate on a later turn. The host keeps the
    // window, the model in it, even when its attach refuses. False when the
    // session refuses or the loop refuses the guest's descriptors.
    [[nodiscard]] GuestAttachStatus create(std::unique_ptr<Window>& model, const Size size) {
        LinuxApplicationWindow entry{};
        entry.model = std::move(model);
        entry.options.title = "";
        entry.options.initial_size = size;
        entry.options.print_metrics_on_close = false;
        entry.options.initially_visible = true;
        entry.options.first_frame_show_ceiling = ceiling_;
        window_ = gui_forms::detail::make_library_shared<NativeWindow>(runtime_, std::move(entry));
        // Kept by the run (reclaim) as a window of its own, never retired.
        (*window_).initial = true;
        runtime_.windows.push_back(window_);
        try {
            (*window_).attach();
        } catch (...) {
            // The refusal: out of the run, kept here with its model.
            forget_window();
            return GuestAttachStatus::host_refused;
        }
        if (!start_watching()) {
            return GuestAttachStatus::no_loop;
        }
        // The first turn now: its paint stages the first frame.
        turn();
        return GuestAttachStatus::attached;
    }

    GuestAttachStatus reattach(const GuestParent& parent) override {
        if (!window_ || (*window_).closed) {
            return GuestAttachStatus::surface_lost;
        }
        const GuestX11Parent* const x11 = x11_parent(parent);
        if (x11 == nullptr || !same_display(*x11)) {
            return GuestAttachStatus::wrong_parent;
        }
        const ::Window next = static_cast<::Window>((*x11).window);
        runtime_.guest_parent = next;
        XReparentWindow(runtime_.display, (*window_).xid, next, 0, 0);
        // first-frame-show: shown before, its raster holds its frame; the
        // gate maps it at once.
        (*window_).action(ActionKind::show);
        // Done at the server before attach returns: the embedder may read
        // its window tree on its own connection next.
        XSync(runtime_.display, False);
        turn();
        return GuestAttachStatus::attached;
    }

    void detach() noexcept override {
        if (!window_ || (*window_).closed) {
            return;
        }
        (*window_).action(ActionKind::hide);
        // Out of the embedder's window, unmapped: the root holds it.
        XReparentWindow(runtime_.display, (*window_).xid, DefaultRootWindow(runtime_.display), 0, 0);
        XSync(runtime_.display, False);
    }

    void set_size(const Size size) override {
        if (!window_ || (*window_).closed) {
            return;
        }
        const double scale = (*window_).scale();
        // The resize reaches the model through ConfigureNotify, laid out at
        // the next settle.
        XResizeWindow(runtime_.display, (*window_).xid, device_extent(size.width, scale),
                      device_extent(size.height, scale));
        XFlush(runtime_.display);
        turn();
    }

    GuestPump pump() override {
        GuestPump result{};
        if (!pumped_) {
            return result;
        }
        const RunWait wait = runtime_.guest_step();
        result.ran = true;
        if (wait.milliseconds >= 0) {
            result.next_turn = stxlib::Optional<std::chrono::milliseconds>::of(std::chrono::milliseconds{wait.milliseconds});
        }
        return result;
    }

private:
    static void turn_now(void* const context) noexcept {
        LinuxGuestHost& host = *static_cast<LinuxGuestHost*>(context);
        host.turn();
    }

    // One turn from the embedder's loop (a watched descriptor, the timer) or
    // from a call here, then the timer for the next deadline.
    void turn() noexcept {
        if (loop_ == nullptr) {
            return;
        }
        const RunWait wait = runtime_.guest_step();
        if (wait.milliseconds < 0) {
            if (timer_running_) {
                (*loop_).stop_timer();
                timer_running_ = false;
            }
            return;
        }
        const std::chrono::milliseconds period{std::max(wait.milliseconds, 1)};
        if (timer_running_ && period == timer_period_) {
            return;
        }
        timer_running_ = (*loop_).start_timer(period, GuestLoopCall{&LinuxGuestHost::turn_now, this});
        timer_period_ = period;
    }

    [[nodiscard]] bool start_watching() {
        if (pumped_) {
            return true;
        }
        if (loop_ == nullptr) {
            return false;
        }
        const GuestLoopCall call{&LinuxGuestHost::turn_now, this};
        connection_watched_ = (*loop_).watch(ConnectionNumber(runtime_.display), call);
        wake_watched_ = (*loop_).watch(runtime_.wake_pipe[0], call);
        return connection_watched_ && wake_watched_;
    }

    void stop_watching() noexcept {
        if (loop_ == nullptr) {
            return;
        }
        if (connection_watched_) {
            (*loop_).unwatch(ConnectionNumber(runtime_.display));
            connection_watched_ = false;
        }
        if (wake_watched_) {
            (*loop_).unwatch(runtime_.wake_pipe[0]);
            wake_watched_ = false;
        }
        if (timer_running_) {
            (*loop_).stop_timer();
            timer_running_ = false;
        }
    }

    // The guest's connection is to the display the parent's names.
    [[nodiscard]] bool same_display(const GuestX11Parent& parent) const noexcept {
        const char* const ours = XDisplayString(runtime_.display);
        const char* const theirs = XDisplayString(static_cast<Display*>(parent.display));
        const bool same = ours != nullptr && theirs != nullptr && std::strcmp(ours, theirs) == 0;
        return same;
    }

    void forget_window() noexcept {
        std::vector<std::shared_ptr<NativeWindow>>& windows = runtime_.windows;
        windows.erase(std::remove(windows.begin(), windows.end(), window_), windows.end());
    }

    Runtime runtime_;
    GuestLoop* loop_;
    bool pumped_;
    std::chrono::milliseconds ceiling_;
    std::shared_ptr<NativeWindow> window_{};
    bool connection_watched_{};
    bool wake_watched_{};
    bool timer_running_{};
    std::chrono::milliseconds timer_period_{};
};

} // namespace

gui_forms::detail::GuestHostMade make_linux_guest_host(std::unique_ptr<Window>& model, const GuestParent& parent,
                                                       const GuestOptions& options, const Size size) {
    gui_forms::detail::GuestHostMade made{};
    const GuestX11Parent* const x11 = x11_parent(parent);
    if (x11 == nullptr || !model) {
        made.status = GuestAttachStatus::wrong_parent;
        return made;
    }
    if (options.loop == nullptr && !options.pumped) {
        made.status = GuestAttachStatus::no_loop;
        return made;
    }
    std::unique_ptr<LinuxGuestHost> host;
    try {
        host = std::make_unique<LinuxGuestHost>(*x11, options);
    } catch (const std::exception&) {
        // The display did not open: the model stays with the caller.
        made.status = GuestAttachStatus::host_refused;
        return made;
    }
    made.status = (*host).create(model, size);
    // Refused after the window took the model: the host keeps both.
    made.host = std::move(host);
    return made;
}

} // namespace gui_forms::host::linux_detail

namespace gui_forms::detail {

// guest_host.hpp: the X11 guest.
GuestHostMade make_guest_host(std::unique_ptr<Window>& model, const GuestParent& parent, const GuestOptions& options,
                              const Size size) {
    GuestHostMade made = host::linux_detail::make_linux_guest_host(model, parent, options, size);
    return made;
}

} // namespace gui_forms::detail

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
// - no signal handler, no accessibility bridge (a later stage), no locale
//   modifiers, no environment read; the session bus only while a file
//   chooser holds it (the desktop portal's, linux_portal_file_chooser.hpp),
//   its descriptor then watched as the connection's is;
// - Xlib's error handler is the process's, and its default ends the
//   process: every call here and every turn runs inside a guest error scope
//   (ForeignWindowErrors::guest_connection), which takes each error of the
//   guest's own connection, such as a request naming a window the embedder
//   destroyed.
//
// Detach unmaps the window and moves it to the root (unmapped, so no
// window manager manages it); attach moves it under the new parent and
// maps it again (shown before: at once). An X window cannot outlive its
// parent: when the embedder destroys the parent before detach, the guest's
// window goes too (DestroyNotify). After that turn the guest makes its
// window again under the root, unmapped, which is the detached state, and
// reports the loss (GuestOptions::parent_lost); the model, its session and
// its raster were never touched, so attach maps it at once.

#include "linux_host_internal.hpp"
#include "../services/x11_foreign_window.hpp"
#include "../../../core/failure/fail_fast.hpp"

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
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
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
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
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
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
        if (window_ && !(*window_).closed && (*window_).guest_window_lost) {
            // Lost since the last turn and not yet made again.
            take_lost_window();
        }
        if (!window_ || (*window_).closed || (*window_).xid == 0) {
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
        // stxc-wait: host-unbounded an Xlib round trip that puts the guest in its parent (Xlib has no deadline)
        XSync(runtime_.display, False);
        turn();
        return GuestAttachStatus::attached;
    }

    void detach() noexcept override {
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
        if (!window_ || (*window_).closed || (*window_).xid == 0) {
            return;
        }
        (*window_).action(ActionKind::hide);
        // Out of the embedder's window, unmapped: the root holds it.
        XReparentWindow(runtime_.display, (*window_).xid, DefaultRootWindow(runtime_.display), 0, 0);
        // stxc-wait: host-unbounded an Xlib round trip that takes the guest out of its parent (Xlib has no deadline)
        XSync(runtime_.display, False);
    }

    void set_size(const Size size) override {
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
        if (!window_ || (*window_).closed || (*window_).xid == 0) {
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

    void retire() noexcept override {
        stop_watching();
        loop_ = nullptr;
    }

    GuestPump pump() override {
        GuestPump result{};
        if (!pumped_) {
            return result;
        }
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
        const RunWait wait = runtime_.guest_step();
        take_lost_window();
        result.ran = true;
        if (wait.milliseconds >= 0) {
            result.next_turn = stxlib::Optional<std::chrono::milliseconds>::of(std::chrono::milliseconds{wait.milliseconds});
        }
        return result;
    }

private:
    // The embedder's loop calls this: a turn (core/failure/fail_fast.hpp,
    // GuestTurnScope), so that a GuestSurface its handlers destroy goes only
    // once turn() has returned.
    static void turn_now(void* const context) noexcept {
        const gui_forms::detail::GuestTurnScope turn{};
        LinuxGuestHost& host = *static_cast<LinuxGuestHost*>(context);
        host.turn();
    }

    // One turn from the embedder's loop (a watched descriptor, the timer) or
    // from a call here, then the timer for the next deadline.
    void turn() noexcept {
        if (loop_ == nullptr) {
            return;
        }
        const ForeignWindowScope errors(runtime_.display, 0, ForeignWindowErrors::guest_connection);
        const RunWait wait = runtime_.guest_step();
        take_lost_window();
        // Retired in this turn (its GuestSurface destroyed by a handler):
        // the loop is no longer the host's to use.
        if (loop_ == nullptr) {
            return;
        }
        watch_bus();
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

    // The window went with its parent this turn (NativeWindow::event): made
    // again under the root, unmapped, as detach leaves it, and reported.
    // When the server refuses, the window stays lost (attach then answers
    // surface_lost); the loss is reported either way.
    void take_lost_window() noexcept {
        if (!window_ || (*window_).closed || !(*window_).guest_window_lost) {
            return;
        }
        const ::Window root = DefaultRootWindow(runtime_.display);
        runtime_.guest_parent = root;
        static_cast<void>(gui_forms::detail::call_failing_fast("linux.guest.rebuild_window",
                                                               &NativeWindow::rebuild_guest_window, *window_, root));
        // stxc-wait: host-unbounded an Xlib round trip that makes the guest's window again (Xlib has no deadline)
        XSync(runtime_.display, False);
        parent_lost();
    }

    // The bus a file chooser holds, watched as the connection is while it is
    // held (Runtime::guest_bus_descriptor); a pumped guest's turns serve it.
    void watch_bus() noexcept {
        if (pumped_ || loop_ == nullptr) {
            return;
        }
        const int descriptor = runtime_.guest_bus_descriptor();
        if (descriptor == bus_watched_) {
            return;
        }
        if (bus_watched_ >= 0) {
            (*loop_).unwatch(bus_watched_);
            bus_watched_ = -1;
        }
        if (descriptor >= 0 && (*loop_).watch(descriptor, GuestLoopCall{&LinuxGuestHost::turn_now, this})) {
            bus_watched_ = descriptor;
        }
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
        if (bus_watched_ >= 0) {
            (*loop_).unwatch(bus_watched_);
            bus_watched_ = -1;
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
    int bus_watched_{-1};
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

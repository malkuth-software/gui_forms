#include "linux_event_wait.hpp"

#if defined(GUI_FORMS_LINUX_DBUS)
#include "../services/linux_desktop_bus.hpp"
#endif

#include <glib.h>
#include <poll.h>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace gui_forms::host::linux_detail {
namespace {

// The bus loop's descriptor, or -1 without one.
int bus_descriptor() noexcept {
#if defined(GUI_FORMS_LINUX_DBUS)
    LinuxDesktopBus* const bus = LinuxDesktopBus::current();
    if (bus != nullptr) {
        return (*bus).wait_descriptor();
    }
#endif
    return -1;
}

void serve_bus() noexcept {
#if defined(GUI_FORMS_LINUX_DBUS)
    LinuxDesktopBus* const bus = LinuxDesktopBus::current();
    if (bus != nullptr) {
        (*bus).serve();
    }
#endif
}

// The wait without GLib's context (another thread owns it, or its
// descriptors changed between the two queries): polls the display, wake
// and bus descriptors alone for `milliseconds` (negative: until one is
// ready), serves the bus, and runs the deferred work. The caller still
// sleeps on its own descriptors, so its loop does not spin.
void wait_without_context(int display_fd, int wake_fd, int milliseconds) {
    pollfd descriptors[3] = {{display_fd, POLLIN, 0}, {wake_fd, POLLIN, 0}, {bus_descriptor(), POLLIN, 0}};
    static_cast<void>(poll(descriptors, 3U, milliseconds));
    if (descriptors[2].revents != 0) {
        serve_bus();
    }
    accessibility_run_deferred();
}

} // namespace

void accessibility_dispatch() {
    for (int i = 0; i < 16 && g_main_context_pending(nullptr); ++i) {
        g_main_context_iteration(nullptr, false);
    }
    serve_bus();
    accessibility_run_deferred();
}

// One iteration of the default main context that also wakes on the display
// connection, the host's wake descriptor and the bus loop: prepare, query
// its descriptors (twice: once for the count), poll all of them for at most
// `milliseconds` (negative: the context's own timeout) or not at all when a
// source is ready, then check and dispatch, and serve the bus. When the
// context is another thread's, the wait is on the host's own descriptors
// (wait_without_context): returning at once would spin the run loop.
void accessibility_wait(int display_fd, int wake_fd, int milliseconds) {
    GMainContext* context = g_main_context_default();
    if (!g_main_context_acquire(context)) {
        wait_without_context(display_fd, wake_fd, milliseconds);
        return;
    }
    gint priority = 0;
    gint timeout = -1;
    const gboolean ready = g_main_context_prepare(context, &priority);
    int count = g_main_context_query(context, priority, &timeout, nullptr, 0);
    // The descriptor capacity stays the int it was counted as, so passing it
    // back to GLib (query and check) narrows nothing.
    const int capacity = std::max(0, count);
    std::vector<GPollFD> native(static_cast<std::size_t>(capacity));
    count = g_main_context_query(context, priority, &timeout, native.data(), capacity);
    if (count > capacity) {
        g_main_context_release(context);
        wait_without_context(display_fd, wake_fd, milliseconds);
        return;
    }
    // The display, wake and bus descriptors first, then the context's, in
    // order. A descriptor of -1 is skipped by poll.
    constexpr std::size_t own_descriptors = 3U;
    std::vector<pollfd> descriptors{{display_fd, POLLIN, 0}, {wake_fd, POLLIN, 0}, {bus_descriptor(), POLLIN, 0}};
    for (const GPollFD& descriptor : native) {
        const pollfd entry{descriptor.fd, static_cast<short>(descriptor.events), 0};
        descriptors.push_back(entry);
    }
    int wait = timeout;
    if (milliseconds >= 0 && timeout < 0) {
        wait = milliseconds;
    }
    if (milliseconds >= 0 && timeout >= 0) {
        wait = std::min(milliseconds, timeout);
    }
    if (ready) {
        wait = 0;
    }
    static_cast<void>(poll(descriptors.data(), descriptors.size(), wait));
    for (std::size_t i = 0; i < native.size(); ++i) {
        // index: descriptors holds own_descriptors, then one per native entry.
        native[i].revents = descriptors[i + own_descriptors].revents;
    }
    const gboolean dispatch = g_main_context_check(context, priority, native.data(), capacity);
    if (dispatch) {
        g_main_context_dispatch(context);
    }
    g_main_context_release(context);
    if (descriptors[2].revents != 0) {
        serve_bus();
    }
    accessibility_run_deferred();
}

} // namespace gui_forms::host::linux_detail

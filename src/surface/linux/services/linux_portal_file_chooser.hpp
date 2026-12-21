#pragma once
// An X11 guest's file-open chooser: the XDG desktop portal's
// (org.freedesktop.portal.FileChooser.OpenFile on org.freedesktop.portal.
// Desktop), over the session bus through STXlib's D-Bus client
// (LinuxDesktopBus), parented to the embedder's top-level window
// ("x11:<window>"). The owner's ruling (2026-12-21): "file open dialogues
// only, it need not be ours".
//
// Asynchronous, with no loop of its own: begin sends OpenFile and returns;
// the portal's reply names its request object, and the Response signal on
// that object ends the dialog. Both arrive while the guest serves the bus
// in its turns (Runtime::guest_step), which the embedder's loop runs: the
// bus's descriptor joins the guest's watched descriptors while the chooser
// holds the bus (LinuxGuestHost). The Response may come before the reply
// does; it is matched on the request path the portal derives from our
// unique name and the handle token as well.
//
// Refused only when no portal answers: no session bus (begin's status), or
// an error reply to OpenFile (no portal, or one without a FileChooser),
// which ends the dialog unsupported. UI thread only.
#include "gui_forms/host/types/host_types.hpp"

#include <stxlib/dbus_connection.hpp>

#include <cstdint>
#include <string>

namespace gui_forms::host::linux_detail {

class LinuxDesktopBus;

class PortalFileChooser final {
public:
    // Where the chooser's end goes: once per begun dialog, after the
    // chooser is ready to begin again.
    struct EndSink final {
        void* context{};
        void (*ended)(void* context, const HostDialogResult& result) noexcept{};
    };

    explicit PortalFileChooser(EndSink sink) noexcept;
    // Forgets the call and the watch, and lets the bus go: a dialog still
    // open ends without a report (the portal's late Response finds nothing).
    ~PortalFileChooser();
    PortalFileChooser(const PortalFileChooser&) = delete;
    PortalFileChooser& operator=(const PortalFileChooser&) = delete;
    PortalFileChooser(PortalFileChooser&&) = delete;
    PortalFileChooser& operator=(PortalFileChooser&&) = delete;

    // Sends OpenFile for `request` (an open-file request) over `parent`, a
    // top-level window: accepted when it was sent; unsupported without a
    // session bus; backend_failure when the call could not be sent;
    // modal_limit while one runs.
    [[nodiscard]] HostServiceStatus begin(std::uint64_t parent, const HostDialogRequest& request);
    // A dialog was begun and has not ended.
    [[nodiscard]] bool running() const noexcept { return running_; }
    // The bus loop's descriptor while the chooser holds the bus, else -1.
    [[nodiscard]] int wait_descriptor() const noexcept;

private:
    static void opened(void* context, const stxlib::dbus::Incoming& reply) noexcept;
    static void responded(void* context, const stxlib::dbus::Incoming& signal) noexcept;
    void answer_response(const stxlib::dbus::Incoming& signal);
    // Ends the running dialog with `result`: the watch goes, then the sink
    // hears it.
    void end(HostDialogResult result) noexcept;

    EndSink sink_;
    // Held from the first begin to the destructor: a release inside a
    // signal would end the loop that is serving it.
    LinuxDesktopBus* bus_{};
    HostOpenFileDialogRequest request_{};
    std::uint64_t request_id_{};
    std::string token_{};
    // The request object, once the reply named it.
    std::string handle_{};
    std::uint32_t tokens_made_{};
    stxlib::u32 call_{};
    stxlib::u32 watch_{};
    bool running_{};
};

} // namespace gui_forms::host::linux_detail

#include "linux_portal_file_chooser.hpp"

#include "linux_desktop_bus.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "../../../host/linux/services/portal_file_chooser_parse.hpp"

#include <stxlib/text.hpp>
#include <stxlib/vector.hpp>

#include <cstring>
#include <utility>
#include <variant>

namespace gui_forms::host::linux_detail {
namespace {

using stxlib::Byte;
using stxlib::TextView;
using stxlib::Vector;
namespace dbus = stxlib::dbus;

constexpr TextView portal_name = "org.freedesktop.portal.Desktop";
constexpr TextView portal_path = "/org/freedesktop/portal/desktop";
constexpr TextView chooser_interface = "org.freedesktop.portal.FileChooser";
constexpr TextView request_interface = "org.freedesktop.portal.Request";

bool same_text(const TextView text, const std::string& expected) noexcept {
    const bool equal = text.count() == expected.size() && std::memcmp(text.data(), expected.data(), expected.size()) == 0;
    return equal;
}

// "guiforms", the chooser's address and a count, in hexadecimal: unique in
// the process while the chooser lives, and only [A-Za-z0-9_], as a request
// object's last element must be.
std::string make_token(const void* const chooser, const std::uint32_t count) {
    constexpr char digits[] = "0123456789abcdef";
    std::string token = "guiforms";
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(chooser);
    for (int shift = static_cast<int>(sizeof(std::uintptr_t) * 8U) - 4; shift >= 0; shift -= 4) {
        token += digits[(address >> static_cast<unsigned>(shift)) & 0xfU];
    }
    token += '_';
    for (int shift = 28; shift >= 0; shift -= 4) {
        token += digits[(count >> static_cast<unsigned>(shift)) & 0xfU];
    }
    return token;
}

} // namespace

PortalFileChooser::PortalFileChooser(const EndSink sink) noexcept : sink_(sink) {}

PortalFileChooser::~PortalFileChooser() {
    if (bus_ == nullptr) {
        return;
    }
    dbus::Bus& session = (*bus_).session();
    if (call_ != 0U) {
        session.forget(call_);
    }
    if (watch_ != 0U) {
        session.unwatch(watch_);
    }
    bus_ = nullptr;
    LinuxDesktopBus::release();
}

int PortalFileChooser::wait_descriptor() const noexcept {
    const int descriptor = bus_ != nullptr ? (*bus_).wait_descriptor() : -1;
    return descriptor;
}

HostServiceStatus PortalFileChooser::begin(const std::uint64_t parent, const HostDialogRequest& request) {
    HostServiceStatus status{};
    const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload);
    if (open == nullptr) {
        status.error = HostServiceError::unsupported;
        return status;
    }
    if (running_) {
        status.error = HostServiceError::modal_limit;
        return status;
    }
    if (bus_ == nullptr) {
        bus_ = LinuxDesktopBus::acquire();
    }
    if (bus_ == nullptr || !(*bus_).session().open_now()) {
        // No session bus: no portal can answer.
        status.error = HostServiceError::unsupported;
        return status;
    }
    dbus::Bus& session = (*bus_).session();
    tokens_made_ = tokens_made_ + 1U;
    token_ = make_token(this, tokens_made_);
    handle_.clear();
    // The Response of any request object of the portal's; responded keeps
    // ours (handle_, or the path the token names).
    dbus::SignalRule rule{};
    rule.sender = portal_name;
    rule.interface = request_interface;
    rule.member = "Response";
    const stxlib::OperationResult<stxlib::u32> watched = session.watch(rule, dbus::SignalHandler{this, &responded});
    if (watched.failed()) {
        status.error = HostServiceError::backend_failure;
        return status;
    }
    watch_ = *watched.value();
    Vector<Byte> body{};
    if (!write_portal_open_file(body, parent, token_, *open)) {
        session.unwatch(watch_);
        watch_ = 0U;
        status.error = HostServiceError::backend_failure;
        return status;
    }
    const dbus::CallTarget target{portal_name, portal_path, chooser_interface, "OpenFile"};
    const stxlib::OperationResult<stxlib::u32> called =
        session.call(target, "ssa{sv}", body.view(), dbus::ReplyHandler{this, &opened}, 0U);
    if (called.failed()) {
        session.unwatch(watch_);
        watch_ = 0U;
        status.error = HostServiceError::backend_failure;
        return status;
    }
    call_ = *called.value();
    request_ = *open;
    request_id_ = request.request_id;
    running_ = true;
    return status;
}

void PortalFileChooser::opened(void* const context, const dbus::Incoming& reply) noexcept {
    PortalFileChooser& chooser = *static_cast<PortalFileChooser*>(context);
    chooser.call_ = 0U;
    if (!chooser.running_) {
        return;
    }
    if ((*reply.header).type != dbus::MessageType::method_return) {
        // No portal, or none with a file chooser: the one refusal.
        HostDialogResult refused{};
        refused.request_id = chooser.request_id_;
        refused.status.error = HostServiceError::unsupported;
        chooser.end(std::move(refused));
        return;
    }
    dbus::Reader body = reply.body();
    TextView handle{};
    if (body.object_path(handle)) {
        chooser.handle_.assign(handle.data(), handle.count());
    }
}

void PortalFileChooser::responded(void* const context, const dbus::Incoming& signal) noexcept {
    PortalFileChooser& chooser = *static_cast<PortalFileChooser*>(context);
    gui_forms::detail::call_failing_fast("linux.portal.file_chooser_response", &PortalFileChooser::answer_response,
                                         chooser, signal);
}

void PortalFileChooser::answer_response(const dbus::Incoming& signal) {
    if (!running_ || bus_ == nullptr) {
        return;
    }
    const TextView path = (*signal.header).path;
    bool ours = !handle_.empty() && same_text(path, handle_);
    if (!ours) {
        // Before the reply named it: the path the portal makes from our
        // unique name and the token.
        const TextView unique = (*bus_).session().connection().unique_name();
        const std::string predicted = portal_request_path(std::string_view(unique.data(), unique.count()), token_);
        ours = same_text(path, predicted);
    }
    if (!ours) {
        return;
    }
    HostDialogResult result{};
    result.request_id = request_id_;
    HostPathDialogResult paths{};
    PortalFileChoice choice{};
    const bool read = read_portal_open_file_response(signal.body(), request_, choice);
    if (!read || choice.response > 1U) {
        // An answer of another shape, or the chooser ended another way.
        result.status.error = HostServiceError::backend_failure;
        result.payload = std::move(paths);
        end(std::move(result));
        return;
    }
    if (choice.response == 1U) {
        paths.outcome = HostDialogOutcome::cancelled;
        result.payload = std::move(paths);
        end(std::move(result));
        return;
    }
    if (choice.paths.empty()) {
        // Chosen, but nothing local: no path the program can open.
        result.status.error = HostServiceError::backend_failure;
        result.payload = std::move(paths);
        end(std::move(result));
        return;
    }
    if (!request_.allow_multiple) {
        choice.paths.resize(1U);
    }
    paths.outcome = HostDialogOutcome::accepted;
    paths.paths = std::move(choice.paths);
    paths.chosen_filter = choice.chosen_filter;
    result.payload = std::move(paths);
    end(std::move(result));
}

void PortalFileChooser::end(HostDialogResult result) noexcept {
    if (bus_ != nullptr) {
        dbus::Bus& session = (*bus_).session();
        if (call_ != 0U) {
            session.forget(call_);
            call_ = 0U;
        }
        if (watch_ != 0U) {
            session.unwatch(watch_);
            watch_ = 0U;
        }
    }
    running_ = false;
    handle_.clear();
    // Last: the sink may begin again.
    if (sink_.ended != nullptr) {
        sink_.ended(sink_.context, result);
    }
}

} // namespace gui_forms::host::linux_detail
